#include "config.h"
#include "hotkeys.h"
#include "defs.h"
#include "menu.h"
#include "vars.h"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <algorithm>
#include <string>
#include <vector>

/*
 * The .cfg config format, writer and reader.
 *
 * Structured and indented like JSON, but written to be read by a person first:
 * every value carries a comment naming the control and spelling the value out
 * in the words the menu itself uses. `pepperTarget = 2` tells you nothing;
 * `pepperTarget = 2   # Pick = Highest threat` tells you everything.
 *
 * The file mirrors the menu's own shape, category > tab > group > control, so
 * finding a setting in the file takes the same knowledge as finding it on
 * screen. Both directions walk the tables in defs.h, so a control persists the
 * moment it is declared there.
 *
 * There is no serialisation library anywhere below, and no object model. The
 * writer is a sequence of std::fprintf calls onto a C file handle, and the
 * reader is one ReadLine into a fixed 512-byte array of characters plus two
 * pointers into that same array. Nothing is ever allocated, nothing is parsed
 * into a tree, and there is no intermediate document to inspect: a line is
 * read, understood and applied to a live setting before the next line is
 * fetched. Coming from JSON.parse or Jackson, the thing to unlearn is that
 * there is any object between the file and the fields.
 *
 * What Save emits:
 *
 *     # VINTAGE config              five header lines, all comments
 *     ...
 *     settings {
 *       Pantry {                    a Category
 *         Pepper {                  a Tab
 *           SKILLET {               a Group
 *             pepperEnabled   = true                  # Enabled
 *             pepperFieldOfView  = 180                   # Field of view = 180°
 *             inventoryWear = 0.07                  # Wear = 0.07
 *             screenPanels = [Keybinds, Damage]  # Panels
 *             accentColor = {                # Accent colour
 *               mode      = Gradient         # how the stops combine
 *               primary   = #4C7A99FF
 *               secondary = #12121600
 *             }
 *           }
 *         }
 *       }
 *     }
 *
 *     keybinds {
 *       pepperEnabled = { key = F, mode = Toggle, set = on }   # Enabled
 *     }
 *
 *     scripts {
 *       peek_assist.lua = loaded
 *     }
 *
 * What Load accepts is a much smaller language than that. It never validates a
 * brace or an indent: a line is a section header only when it is exactly
 * settings, keybinds or scripts plus an optional '{', and every other line is
 * read as `identifier = value`, meaning a control id, or a stop name while a
 * colour block is open, or a script name inside the scripts section. Anything
 * it does not recognise is dropped in silence.
 *
 * That forgiveness is deliberate, but it stops short of letting one damaged
 * line eat the rest of the file. A colour block that lost its closing brace is
 * closed again by the first key that is not a stop name and by the next section
 * header, and a control id that merely begins with the word "settings" is not a
 * section header. Each guard is at the line that needs it, and they exist
 * because the failure they prevent is silent: every later setting keeps its
 * default and nothing says so.
 *
 * Saving is atomic. The writer fills `<name>.cfg.tmp` and only then moves it
 * over the real file, so a crash or a full disk half way through leaves the
 * previous config intact rather than a truncated one that loads as garbage.
 *
 * Two text types meet in this file and the split between them is deliberate.
 * PATHS are WCHAR and every Win32 call that takes one is the W form, because
 * the A forms convert through the process code page: a user whose profile
 * directory holds a character the code page cannot spell gets a mangled
 * module directory back, and then nothing saves, nothing lists, and the menu
 * forgets every setting on every launch without one word on screen to say so.
 * NAMES are char and stay char, because a config name is a Control id and
 * .cfg text, and widening it would spread through the whole parser for no
 * gain. The two meet in exactly two places: ConfigPath widens a name onto the
 * end of the directory, and List narrows a filename found on disk back into an
 * Entry. Both go through CP_UTF8 in both directions, so a name round-trips,
 * and both check the conversion rather than assuming it fits.
 */
namespace menu::config
{
    /*
     * An unnamed namespace makes everything inside it private to this one .cpp
     * file, the way a top-level function in a JS module is invisible until it
     * is exported. Nothing between here and the closing brace can be named,
     * called or linked against from another file, which is why these helpers
     * can have blunt names like Trim and Split without colliding with anything.
     */
    namespace
    {
        /**
         * Spaces per nesting level in the emitted file.
         *
         * `constexpr` marks a compile-time constant, the equivalent of Java's
         * `static final int`. The value is baked into every use, so it costs
         * nothing at runtime and cannot be reassigned.
         */
        constexpr int INDENT_SPACES = 2;

        /**
         * Bounds a value to a range, returning the nearer edge when it is
         * outside. Used on the way in for every number the file supplies, and
         * on the way out for the indices that address a fixed table.
         *
         * The low test is written inverted, `!(value >= minValue)`, and must
         * stay that way. Every comparison against a NaN is false, so the
         * obvious `value < minValue` spelling takes neither branch and hands
         * the NaN straight back unclamped. A hand-edited .cfg saying
         * `oliveSmoothing = nan` reaches here through atof and the guard does
         * nothing: the NaN lands in a live Settings float, and from there in
         * slider arithmetic, in a colour pulse speed and in the draw calls fed
         * by both, where it spreads through every value it touches rather than
         * failing anywhere a user could see. Negating the ordered test makes
         * the unordered case fall to the minimum instead. Behaviour is
         * unchanged for ints and for every ordered value.
         */
        template <typename T>
        T Clamp(T value, T minValue, T maxValue)
        {
            return !(value >= minValue) ? minValue : (value > maxValue ? maxValue : value);
        }

        /**
         * Widens a float for a printf-style call.
         *
         * Varargs promote float to double anyway; the explicit cast is only so
         * -Wdouble-promotion stays quiet at every %f call site below.
         */
        double AsDouble(float value) { return static_cast<double>(value); }

        /**
         * The directory every config lives in, with its trailing backslash,
         * written into the caller's buffer.
         *
         * `WCHAR (&out)[MAX_PATH]` is a reference to an array of exactly
         * MAX_PATH wide characters: the caller's buffer itself, not a copy, and
         * the length is part of the type so no separate size argument is
         * needed. The buffer is written in place, which is the normal shape for
         * the Win32 calls this wraps.
         *
         * GetModuleFileNameW(nullptr) is the HOST executable, not this module,
         * so when the menu is injected into a game the configs land beside the
         * game's exe rather than beside whatever wrote them, and configs appear
         * to vanish when the same build is loaded into a different host. That
         * is the deliberate choice, not an oversight: the configs follow the
         * game they were tuned for.
         *
         * Its return value is the whole failure report and must not be
         * discarded. It is 0 when the call failed outright, and on a path
         * longer than the buffer it is the buffer size with the text truncated
         * and, on the pre-Windows-10 behaviour this may still meet, not
         * necessarily terminated. Ignoring it left `out` holding whatever the
         * stack happened to contain, which strrchr then searched: the config
         * directory became a fragment of an unrelated path, and Save either
         * failed or wrote somewhere nobody would look. Both cases come back as
         * 0 here so every caller can turn them into "no config" rather than
         * into a wrong one.
         *
         * @return  how many wide characters were written, so a caller can
         *          append straight onto the end without measuring again, or 0
         *          when there is no usable directory
         */
        int ModuleDirectory(WCHAR (&out)[MAX_PATH])
        {
            const DWORD written = GetModuleFileNameW(nullptr, out, MAX_PATH);
            if (written == 0 || written >= MAX_PATH)
                return 0;

            /*
             * A module path always holds a backslash, so a missing one means
             * something is wrong enough that inventing a relative directory
             * would be the worse answer. 0 rather than a bare filename.
             */
            WCHAR* lastSlash = std::wcsrchr(out, L'\\');
            if (!lastSlash)
                return 0;

            lastSlash[1] = L'\0';
            return static_cast<int>(lastSlash + 1 - out);
        }

        /**
         * The one place the on-disk location is decided: `<name>.cfg` in the
         * directory ModuleDirectory names.
         *
         * `name` reaches this from a text box the user types into, so it is a
         * trust boundary and not a filename yet. A backslash, a forward slash
         * or a ".." would walk out of the directory and let a save land
         * anywhere the process can write, and a drive letter or a wildcard
         * would either escape or match. All of them are refused rather than
         * escaped, because there is no legitimate config name containing one.
         *
         * The name arrives as char and the path leaves as WCHAR, so this is one
         * of the two places the encodings meet. Every check below runs on the
         * narrow name, before the widening, and that is the right order: the
         * reserved device names, the separators and the ".." are all ASCII, and
         * UTF-8 never spells an ASCII byte anywhere except as itself, so no
         * multi-byte sequence can smuggle one of them past a byte-wise test.
         *
         * @param out   filled with the full path, and left in an unspecified
         *              state when this returns false
         * @param name  base name, no directory and no extension, UTF-8
         * @return      false when the name is empty, too long, contains
         *              anything that could escape the directory, will not
         *              convert to UTF-16, or there is no module directory to
         *              put it in. Every caller treats false as "do nothing at
         *              all": there is no fallback path and no sanitised second
         *              attempt.
         */
        bool ConfigPath(WCHAR (&out)[MAX_PATH], const char* name)
        {
            if (!name || *name == '\0')
                return false;
            if (std::strstr(name, "..") || std::strpbrk(name, "\\/:*?\"<>|"))
                return false;

            /*
             * Windows resolves these names to a DEVICE in every directory and
             * with any extension, so "NUL" would open the null device: Save
             * reports success having written nothing, Exists says the config is
             * there, and Load comes back empty and wipes the session. They have
             * to be refused by name rather than by path.
             */
            static const char* const RESERVED[] = {
                "CON", "PRN", "AUX", "NUL",
                "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
            };
            const char*       dot       = std::strchr(name, '.');
            const std::size_t stemChars = dot ? static_cast<std::size_t>(dot - name)
                                              : std::strlen(name);
            for (const char* reserved : RESERVED)
                if (std::strlen(reserved) == stemChars &&
                    _strnicmp(name, reserved, stemChars) == 0)
                    return false;

            /*
             * Bounded to what Entry::name can hold. A longer name would save
             * happily and then never appear in List, so the config manager
             * could neither select it nor delete it.
             */
            if (std::strlen(name) >= MAX_CONFIG_NAME)
                return false;

            /*
             * 0 means there is no directory to save into, and it has to be
             * refused rather than treated as an empty prefix: an empty prefix
             * makes "<name>.cfg" a RELATIVE path, which resolves against the
             * process working directory. That is wherever the host was
             * launched from and can change under a running process, so a save
             * would land somewhere List never looks and the config would read
             * as lost rather than as failed.
             */
            const int directoryLength = ModuleDirectory(out);
            if (directoryLength == 0)
                return false;

            /*
             * The name is widened straight onto the end of the directory, and
             * the length is taken from the conversion rather than measured
             * again. CP_UTF8 in both directions is what makes an Entry::name
             * that List narrowed widen back to the same file here.
             *
             * `room` is the whole remaining buffer, so this cannot run past
             * the end: MultiByteToWideChar writes nothing and returns 0 when
             * the result will not fit.
             *
             * MB_ERR_INVALID_CHARS is what makes a byte that is not valid
             * UTF-8 come back as that same 0. Without it the conversion
             * SUCCEEDS and quietly substitutes U+FFFD, so a name the caller
             * got slightly wrong would address a different file than the one
             * it names, and the refusal this whole function exists to perform
             * would be skipped for the one input nobody can read.
             */
            const int room = MAX_PATH - directoryLength;
            const int nameChars = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1,
                                                      out + directoryLength, room);
            if (nameChars <= 0)
                return false;

            /*
             * nameChars counts the terminator, so the text is one shorter.
             * Four more for ".cfg" is what the file will actually be called.
             */
            const int written = (nameChars - 1) + 4;

            /*
             * Four characters of the budget are held back so Save can append
             * ".tmp" to whatever comes back without measuring again. A name
             * that only fits without room for the suffix is refused here
             * rather than overflowing there.
             */
            if (written + 4 >= room)
                return false;

            /* Five wide characters: the four of ".cfg" and its terminator. */
            std::memcpy(out + directoryLength + nameChars - 1, L".cfg", 5 * sizeof(WCHAR));
            return true;
        }

        /* ----------------------------------------------------- writing ---- */

        /**
         * Emits the leading blanks for one nesting level. Purely cosmetic: the
         * reader trims them off again and never counts them.
         */
        void Indent(std::FILE* file, int depth)
        {
            std::fprintf(file, "%*s", depth * INDENT_SPACES, "");
        }

        /**
         * `id = value`, padded so the equals signs line up down a block, then
         * the comment in its own column. That alignment is what turns a wall of
         * assignments into something you can scan.
         *
         * The 20 (key field) and the 44 (comment column) are the alignment
         * contract for the whole file, and WriteColor pads by hand to reach the
         * same gutter. Change one without the other and either the equals signs
         * or the comments stagger down a block, which is the single thing the
         * format exists to provide. A key longer than 20 characters already
         * overflows the field and pushes its comment right; nothing catches it.
         *
         * @param comment  the trailing `# ...` note, or null for none
         */
        void WriteAssignment(std::FILE* file, int depth, const char* key, const char* value,
                    const char* comment)
        {
            Indent(file, depth);
            std::fprintf(file, "%-20s = %s", key, value);

            if (comment && *comment)
            {
                const int used = 20 + 3 + static_cast<int>(std::strlen(value));
                const int gap  = 44 - used;
                std::fprintf(file, "%*s# %s", gap > 0 ? gap : 2, "", comment);
            }
            std::fputc('\n', file);
        }

        /**
         * An RGBA float quad as `#RRGGBBAA`.
         *
         * The +0.5 rounds instead of truncating. 0x47 read back is 71/255,
         * which multiplies out to 70.99998, so a truncating writer would walk
         * every stop one step darker on every save and load cycle.
         *
         * @param rgba     four channels in 0..1 order red, green, blue, alpha
         * @param out      caller's buffer, filled with nine characters and a
         *                 terminating zero
         * @param outSize  capacity of that buffer, which snprintf will not
         *                 exceed
         */
        void HexOf(const float rgba[4], char* out, int outSize)
        {
            std::snprintf(out, outSize, "#%02X%02X%02X%02X",
                          static_cast<int>(rgba[0] * 255.0f + 0.5f),
                          static_cast<int>(rgba[1] * 255.0f + 0.5f),
                          static_cast<int>(rgba[2] * 255.0f + 0.5f),
                          static_cast<int>(rgba[3] * 255.0f + 0.5f));
        }

        /**
         * The only multi-line value in the format: a braced block holding the
         * mode, the stops that mode actually uses, and speed for Pulse. Load
         * recognises it by the '{' in the value and then reads every following
         * key as a stop name, until a line starting with '}' or until a key
         * that is not one of the five ApplyColorKey knows.
         *
         * `const Control& control` is a borrowed, read-only view of a table
         * entry, not a copy of it. Passing it costs one address regardless of
         * how big the struct is, and the const means this function cannot write
         * through it, which is what makes handing out the real table entry safe.
         */
        void WriteColor(std::FILE* file, int depth, const Control& control)
        {
            const ColorValue& color = *static_cast<const ColorValue*>(control.value);

            /*
             * The 3 stands in for IM_ARRAYSIZE(COLOR_MODE_NAMES) - 1, and
             * Load's mode-name search hardcodes 4 for the same table. Add a
             * fifth colour mode and this clamps it back to Pulse on save while
             * the reader never recognises its name, so it resets to Solid.
             */
            const int mode = Clamp(color.mode, 0, 3);

            /*
             * The 20 is a hand-rolled version of WriteAssignment's gutter for a
             * value that is a single '{': 20 for the key field, 3 for " = ", 1
             * for the brace, and 20 more puts the '#' at column 44, exactly
             * where WriteAssignment puts every other one. It has to move
             * whenever WriteAssignment's 44 does, or the colour headers stop
             * lining up with the assignments they sit among.
             */
            Indent(file, depth);
            std::fprintf(file, "%-20s = {%*s# %s\n", control.id, 20, "", control.label);

            WriteAssignment(file, depth + 1, "mode", COLOR_MODE_NAMES[mode],
                            "how the stops combine");

            /*
             * Only the stops this mode actually uses. Printing all three when
             * two are inert is the sort of noise that makes a file unreadable.
             */
            static const char* const STOP_KEYS[] = { "primary", "secondary", "tertiary" };
            const float* const       stops[] = { color.primary, color.secondary, color.tertiary };
            for (int stopIndex = 0; stopIndex < COLOR_MODE_STOP_COUNTS[mode]; ++stopIndex)
            {
                char hex[16];
                HexOf(stops[stopIndex], hex, sizeof(hex));
                WriteAssignment(file, depth + 1, STOP_KEYS[stopIndex], hex, nullptr);
            }

            if (mode == 3)
            {
                char speed[24];
                std::snprintf(speed, sizeof(speed), "%.2f", AsDouble(color.speed));
                WriteAssignment(file, depth + 1, "speed", speed, "cycles per second");
            }

            Indent(file, depth);
            std::fprintf(file, "}\n");
        }

        /**
         * Appends `text` at `used`, but only if the whole of it fits, and
         * moves `used` past it when it does.
         *
         * @param used  read and written: the caller's own length variable,
         *              because `int&` is a reference, so assigning to it here
         *              assigns to the caller's variable. Java would need a
         *              holder object or a returned length for this.
         * @return      false when there was not room, in which case nothing
         *              was written and `used` did not move
         */
        bool AppendBounded(char* out, int outSize, int& used, const char* text)
        {
            const int length = static_cast<int>(std::strlen(text));
            if (used + length + 1 > outSize)
                return false;
            std::memcpy(out + used, text, static_cast<std::size_t>(length));
            used += length;
            out[used] = '\0';
            return true;
        }

        /**
         * A MultiSelect bitmask as `[Keybinds, Damage]`, the one spelling both
         * the settings writer and the keybind writer emit and ParseMask reads
         * back.
         *
         * Names, not a bitmask. `[Keybinds, Damage]` is the whole point of the
         * format; 0b01011 is not something anyone reads. The separator is ", "
         * because ParseMask splits on ',', so no option string in a
         * MultiSelect table may contain one.
         *
         * The room left is tracked by hand, which is the entire reason
         * AppendBounded exists. snprintf returns the length it WOULD have
         * written, not the length it did, so the obvious `cursor +=
         * snprintf(...)` walks the cursor past the end of the buffer the
         * moment the joined names do not fit, and the remaining-size argument
         * then goes negative and wraps to an enormous size_t on the way into
         * the next call. A truncated list is a wrong value in a file; that is
         * a smashed stack. Truncation is the deliberate choice here.
         *
         * @param mask     which options are set, bit i for option i
         * @param outSize  capacity of `out`, terminator included
         */
        void FormatMask(const Control& control, int mask, char* out, int outSize)
        {
            if (outSize <= 0)
                return;
            out[0] = '\0';

            /*
             * One character held back from the body so the closing bracket
             * always fits, however long the option names are.
             */
            const int bodySize = outSize - 1;

            int  used  = 0;
            bool first = true;
            AppendBounded(out, bodySize, used, "[");
            for (int optionIndex = 0; optionIndex < control.optionCount; ++optionIndex)
            {
                if ((mask & (1 << optionIndex)) == 0)
                    continue;

                const int mark = used;
                if (!AppendBounded(out, bodySize, used, first ? "" : ", ") ||
                    !AppendBounded(out, bodySize, used, control.options[optionIndex]))
                {
                    /*
                     * The separator went in and the name did not, so wind back
                     * to before the pair. Truncating at `[A, B, ]` would read
                     * as a list with an empty last option, which is a lie
                     * about the value rather than an obviously short one.
                     */
                    used = mark;
                    out[used] = '\0';
                    break;
                }
                first = false;
            }
            AppendBounded(out, outSize, used, "]");
        }

        /**
         * Per-ControlType serialiser: the value, plus the self-describing
         * comment that is the whole point of the format. Every case here needs
         * a matching case in ApplyValue, except the two that return early:
         * ControlType::Color, whose value is a block rather than a line, and
         * ControlType::Action, which has no value at all and so contributes no
         * line to the file.
         *
         * `Control::value` is a `void*`: a pointer to something whose type has
         * been erased, and the control's ControlType tag is the only record of
         * what that something is. Each static_cast below is an unchecked cast
         * keyed on the tag, the way Java would use Object plus a cast, except
         * that nothing verifies the tag and a wrong one is not a thrown
         * exception but a garbage number written to disk.
         *
         * Both buffers are plain arrays living on the stack. They cease to
         * exist at the closing brace of this function, so nothing may keep a
         * pointer to them; here they are handed straight to WriteAssignment,
         * which finishes with them before returning.
         */
        void WriteControl(std::FILE* file, int depth, const Control& live)
        {
            char value[160];
            char comment[192];

            // A row a bind is holding right now is saved as the value it goes back to, not the held one: a save
            // landing while fake-walk was held wrote "on" as its base, and after a restart the key released to "on"
            Control control = live;
            bool heldToggle = false;
            int heldInt = 0;
            float heldFloat = 0.0f;
            if (const Hotkey* hotkey = hotkeys::Find(&live); hotkey && hotkey->engaged && hotkey->hasPreviousValue)
            {
                switch (live.type)
                {
                case ControlType::Toggle:      heldToggle = hotkey->previousValue >= 0.5f; control.value = &heldToggle; break;
                case ControlType::SliderFloat: heldFloat = hotkey->previousValue;          control.value = &heldFloat;  break;
                case ControlType::SliderInt:
                case ControlType::Dropdown:
                case ControlType::MultiSelect: heldInt = static_cast<int>(hotkey->previousValue); control.value = &heldInt; break;
                default: break;
                }
            }

            switch (control.type)
            {
            case ControlType::Toggle:
                std::snprintf(value, sizeof(value), "%s",
                              *static_cast<bool*>(control.value) ? "true" : "false");
                std::snprintf(comment, sizeof(comment), "%s", control.label);
                break;

            case ControlType::SliderInt:
                std::snprintf(value, sizeof(value), "%d", *static_cast<int*>(control.value));
                std::snprintf(comment, sizeof(comment), "%s = %d%s", control.label,
                              *static_cast<int*>(control.value), control.unit);
                break;

            case ControlType::SliderFloat:
                std::snprintf(value, sizeof(value), "%.*f", control.decimals,
                              AsDouble(*static_cast<float*>(control.value)));
                std::snprintf(comment, sizeof(comment), "%s = %.*f%s", control.label,
                              control.decimals,
                              AsDouble(*static_cast<float*>(control.value)), control.unit);
                break;

            case ControlType::Dropdown:
            {
                const int index = Clamp(*static_cast<int*>(control.value), 0, control.optionCount - 1);
                std::snprintf(value, sizeof(value), "%d", index);
                std::snprintf(comment, sizeof(comment), "%s = %s", control.label,
                              control.options[index]);
                break;
            }

            case ControlType::MultiSelect:
                FormatMask(control, *static_cast<int*>(control.value), value, sizeof(value));
                std::snprintf(comment, sizeof(comment), "%s", control.label);
                break;

            case ControlType::Color:
                WriteColor(file, depth, control);
                return;

            case ControlType::Text:
                /*
                 * Written verbatim, with no quoting, because the field it came
                 * from refuses every character this format reserves. See
                 * textbox.cpp: filtering at the point of entry is what lets the
                 * writer stay a plain %s and the reader stay a plain copy.
                 *
                 * The %.*s width is not decoration. `value` is 160 bytes and a
                 * Text control's buffer is whatever the caller declared, so a
                 * longer one would otherwise overrun this line's buffer;
                 * capacity is passed through so the two cannot disagree.
                 */
                std::snprintf(value, sizeof(value), "%.*s",
                              static_cast<int>(sizeof(value)) - 1,
                              static_cast<const char*>(control.value));
                std::snprintf(comment, sizeof(comment), "%s", control.label);
                break;

            case ControlType::Action:
                /*
                 * A button holds nothing, so there is nothing to write and no
                 * key anyone could put back. It leaves no line in the file at
                 * all, which is why Save counts it out of the header total too.
                 *
                 * A return, not a break, and not a case left off the switch.
                 * `value` and `comment` above are uninitialised stack arrays:
                 * anything that reaches the WriteAssignment below hands %s a
                 * char array with no guaranteed zero byte in it, so printf
                 * walks whatever the stack happened to hold until it finds one.
                 * That writes a garbage line into the .cfg under the button's
                 * id, and reads past the end of the frame while doing it.
                 */
                return;
            }

            WriteAssignment(file, depth, control.id, value, comment);
        }

        /* ----------------------------------------------------- reading ---- */

        /**
         * Strips leading and trailing blanks in place. This is precisely why
         * the indentation in the file is decoration and not syntax.
         *
         * Nothing is copied and no new string is produced. The trailing blanks
         * are overwritten with a zero byte inside the caller's own buffer, and
         * what comes back is a pointer to a position part-way into that same
         * buffer. Strings here are ranges of bytes someone else owns, not
         * values, so calling this twice on the same line keeps shortening the
         * one buffer rather than yielding two independent results.
         *
         * @return  where the trimmed text starts inside `text`
         */
        char* Trim(char* text)
        {
            while (*text == ' ' || *text == '\t') ++text;
            char* end = text + std::strlen(text);
            while (end > text && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ' ||
                                  end[-1] == '\t'))
                *--end = '\0';
            return text;
        }

        /**
         * One line into `out`, ending at '\n', at "\r\n" or at a bare '\r'.
         *
         * This replaces std::fgets, which gets two things wrong for a file
         * people are invited to hand-edit. It stops only at '\n', so a config
         * written with classic-Mac CR endings contains no line break it
         * recognises at all: it returns one buffer-sized fragment and the rest
         * of the file is then discarded unread. And it reports where the line
         * ended only by leaving the terminator in the buffer for strchr to
         * find, so a line carrying an embedded zero byte hides its own newline,
         * the over-long-line guard fires on a line that was complete, and the
         * drain under it swallows the NEXT line whole.
         *
         * An over-long line is truncated and its remainder read and dropped, so
         * a tail piece is never parsed as a line of its own. That is exactly
         * what the old drain existed to do, folded into the one place that
         * actually knows where the line ended.
         *
         * @param out      the caller's buffer, always null-terminated
         * @param outSize  its capacity in bytes, terminator included
         * @return         false only at end of file with nothing read, so a
         *                 final line with no terminator is still delivered
         */
        bool ReadLine(std::FILE* file, char* out, int outSize)
        {
            int next = std::fgetc(file);
            if (next == EOF)
                return false;

            int length = 0;
            for (; next != EOF && next != '\n' && next != '\r'; next = std::fgetc(file))
                if (length < outSize - 1)
                    out[length++] = static_cast<char>(next);

            /*
             * CRLF is one ending and not two. Without this a CRLF file yields
             * an empty line between every real one, which costs nothing here
             * but makes Describe report the blanks it counted.
             */
            if (next == '\r')
            {
                const int after = std::fgetc(file);
                if (after != '\n' && after != EOF)
                    std::ungetc(after, file);
            }

            out[length] = '\0';
            return true;
        }

        /**
         * Whether `value` is a well-formed bind body, and its three fields.
         *
         * Shared rather than local to Load, because Describe has to ask the
         * very same question: its keybind tally is shown beside a config the
         * user has only SELECTED, so counting lines that Load would reject
         * advertises binds which will never appear. One copy of the format
         * string is also what keeps the field widths below in step with the
         * buffers they are written into.
         *
         * setName and its %255 width track the `described` buffer in Save: a
         * MultiSelect writes every chosen option name into this token, so it is
         * as wide as a settings value and not as wide as a number. Narrowing
         * either one clips a long option list and the bind comes back missing
         * options.
         *
         * The mode field stops at '}' as well as at ',' because the `set`
         * clause is optional: the result is only tested against 2, so
         * `{ key = F, mode = Toggle }` is a bind this accepts. Scanned with a
         * bare %15[^,] there is no comma left to stop on, so modeName swallows
         * the closing brace as "Toggle }", every comparison against it misses,
         * and the bind silently loads as Hold.
         *
         * Structure only: it says nothing about whether this build owns the
         * control or whether the key is one that may be bound, which is why
         * Load still tests both afterwards and Describe deliberately tests only
         * the second.
         */
        bool SplitBind(const char* value, char (&keyName)[32], char (&modeName)[16],
                       char (&setName)[256])
        {
            keyName[0]  = '\0';
            modeName[0] = '\0';
            setName[0]  = '\0';
            return std::sscanf(value, "{ key = %31[^,], mode = %15[^,}], set = %255[^}] }",
                               keyName, modeName, setName) >= 2;
        }

        /**
         * Splits `key = value` in place, dropping any trailing comment. This
         * is the entire lexer.
         *
         * '#' means two different things in this format and the order below is
         * what tells them apart. At the front of a line it opens a whole-line
         * comment, and that line is rejected. Anywhere else it opens a trailing
         * comment and is cut away. But a colour stop's value IS a leading '#',
         * as in `primary = #4C7A99FF   # the first stop`, so the search for
         * the comment starts one character in when the value begins with one.
         * Cutting at the first '#' unconditionally, which is the obvious
         * implementation, leaves every stop as the empty string, and the whole
         * colour then silently keeps its compiled-in default because ParseHex
         * declines an empty value rather than complaining about it.
         *
         * The '=' is therefore found BEFORE any comment is stripped, so the
         * key is settled before the ambiguity comes up at all.
         *
         * `char** key` is a pointer to the caller's pointer variable, which is
         * how a C function returns extra results: writing to `*key` assigns the
         * caller's own variable. Both point back into `line`, whose '=' has
         * been overwritten with a zero byte to end the key, so neither outlives
         * the buffer and neither may be freed.
         *
         * @return  false when the line is a comment, holds no '=' or has an
         *          empty key, in which case the caller drops the line
         */
        /**
         * Forward promise so Split can use it: the definition sits further
         * down, next to ParseHex where it belongs. C++ reads a file top to
         * bottom and will not look ahead for a name, so a function used above
         * its definition has to be announced first.
         *
         * @return  0 to 15 for a hex digit, or -1 for anything else
         */
        int HexDigit(char character);

        bool Split(char* line, char** key, char** value)
        {
            const char* start = line;
            while (*start == ' ' || *start == '\t') ++start;
            if (*start == '#')
                return false;

            char* equalsSign = std::strchr(line, '=');
            if (!equalsSign)
                return false;
            *equalsSign = '\0';
            *key = Trim(line);

            char* text = Trim(equalsSign + 1);

            /*
             * A leading '#' is the colour sigil ONLY when hex digits follow it.
             * `primary = #4C7A99FF` is a value, but `pepperTarget =  # Pick`
             * is a key whose value was commented out, and treating that '#' as
             * a sigil hands the comment text through as the value: atoi reads
             * it as 0 and the Dropdown silently jumps to its first option.
             * Commenting a value out has to leave the setting alone.
             */
            const bool sigil    = (text[0] == '#' && HexDigit(text[1]) >= 0);
            char*      comment  = std::strchr(sigil ? text + 1 : text, '#');
            if (comment)
            {
                /* Back off the blanks that were separating the two. */
                while (comment > text && (comment[-1] == ' ' || comment[-1] == '\t'))
                    --comment;
                *comment = '\0';
            }

            *value = text;

            /*
             * An empty value is rejected rather than applied. `pepperFieldOfView =`
             * would otherwise reach ApplyValue, where atoi("") is 0 and the
             * slider clamps to its minimum: a half-written line silently
             * rewrites the setting instead of being skipped like every other
             * line the parser does not understand.
             */
            return **key != '\0' && **value != '\0';
        }

        /**
         * Whether a trimmed line is exactly a section header: the name, then
         * optional blanks and an optional '{', then nothing else.
         *
         * A plain strncmp prefix test is what this replaces, and it was a trap
         * waiting for the first control id, group title or script filename to
         * start with one of these three words. A control called
         * `settingsProfile` would have flipped the parser into the settings
         * section and then been discarded, and inside the keybinds block it
         * would have taken every bind after it down with it, without a word.
         */
        bool IsSection(const char* text, const char* name)
        {
            const std::size_t length = std::strlen(name);
            if (std::strncmp(text, name, length) != 0)
                return false;

            const char* rest = text + length;
            while (*rest == ' ' || *rest == '\t') ++rest;
            if (*rest == '{') ++rest;
            while (*rest == ' ' || *rest == '\t') ++rest;

            /*
             * A trailing comment still ends the header. This runs on the raw
             * trimmed line, before Split has had a chance to strip one, so
             * without the '#' here a header written `keybinds {   # 1 bound`
             * is not recognised: the section never changes, and every hotkey
             * line after it is then parsed as a setting whose value is the
             * whole `{ key = F, ... }` body. The Toggle that owns the id is
             * set to false and the entire hotkey table is lost, silently.
             */
            return *rest == '\0' || *rest == '#';
        }

        /**
         * Linear lookup by id across every tab in Tabs(), first match wins. That is
         * why Control::id has to be unique across the entire tree rather than
         * just within its Group: two controls sharing an id both get written
         * to the file, only the first ever loads back, and a keybind addressed
         * to the second lands on the first.
         *
         * @return  the table entry, or null when no control owns that id
         */
        const Control* FindControl(const char* id)
        {
            int tabCount = 0;
            const Tab* tabs = Tabs(tabCount);
            for (int tabIndex = 0; tabIndex < tabCount; ++tabIndex)
                for (int groupIndex = 0; groupIndex < tabs[tabIndex].groupCount; ++groupIndex)
                    for (int controlIndex = 0;
                         controlIndex < tabs[tabIndex].groups[groupIndex].controlCount; ++controlIndex)
                        if (!tabs[tabIndex].groups[groupIndex].controls[controlIndex].transient
                            && std::strcmp(tabs[tabIndex].groups[groupIndex]
                                            .controls[controlIndex].id, id) == 0)
                            return &tabs[tabIndex].groups[groupIndex]
                                        .controls[controlIndex];
            return nullptr;
        }

        /**
         * Option name back to its index, which is what lets a Dropdown or a
         * MultiSelect be hand-edited in the menu's own words rather than by
         * number.
         *
         * @return  the position in Control::options, or -1 when nothing matches
         */
        int IndexOfOption(const Control& control, const char* name)
        {
            for (int optionIndex = 0; optionIndex < control.optionCount; ++optionIndex)
                if (std::strcmp(control.options[optionIndex], name) == 0)
                    return optionIndex;
            return -1;
        }

        /**
         * One hex digit's value, or -1 when the character is not one. Also the
         * end-of-number test, since every non-digit stops the scan.
         */
        int HexDigit(char character)
        {
            if (character >= '0' && character <= '9') return character - '0';
            if (character >= 'a' && character <= 'f') return character - 'a' + 10;
            if (character >= 'A' && character <= 'F') return character - 'A' + 10;
            return -1;
        }

        /**
         * `#RRGGBBAA` or `#RRGGBB` to a float quad, leaving `out` untouched
         * when the text is anything else.
         *
         * The digits are counted here rather than handed to sscanf's "%x",
         * because the slicing below runs from the top down and "%x" reports
         * only that it read A number, never how wide it was. A hand-written
         * six-digit `#RRGGBB` scanned that way lands as 0x00RRGGBB: red becomes
         * 0, green takes the red digits, blue takes the green, alpha takes the
         * blue, and what should have been an obvious typo turns into an
         * unrelated and mostly transparent colour instead of being rejected.
         * Six digits is a spelling people actually use, so it is accepted
         * outright and given a fully opaque alpha; every other length is
         * refused.
         */
        void ParseHex(const char* text, float out[4])
        {
            while (*text == '#' || *text == ' ') ++text;

            unsigned packed = 0;
            int      digits = 0;
            for (int digit; (digit = HexDigit(text[digits])) >= 0; ++digits)
                packed = (packed << 4) | static_cast<unsigned>(digit);

            /* Trailing rubbish is a typo too, so the whole value has to be digits. */
            if (text[digits] != '\0' || (digits != 6 && digits != 8))
                return;
            if (digits == 6)
                packed = (packed << 8) | 0xFF;

            out[0] = ((packed >> 24) & 0xFF) / 255.0f;
            out[1] = ((packed >> 16) & 0xFF) / 255.0f;
            out[2] = ((packed >> 8) & 0xFF) / 255.0f;
            out[3] = (packed & 0xFF) / 255.0f;
        }

        /**
         * `[Keybinds, Damage]` back to a bitmask, the inverse of FormatMask.
         *
         * Shared by the settings reader and the keybind reader, because both
         * ends of the file now spell a MultiSelect the same way. An
         * unrecognised token is dropped rather than rejecting the whole line,
         * so a partially hand-mangled list still loads the options it did spell
         * correctly, and a missing bracket costs nothing.
         *
         * @return  bit i set for each option i named in the list
         */
        int ParseMask(const Control& control, const char* value)
        {
            /*
             * strtok_s writes zero bytes over the separators it finds, so it
             * needs a buffer it is allowed to destroy. `value` belongs to the
             * caller's line, hence the copy into this local array first.
             */
            char buffer[224];
            std::snprintf(buffer, sizeof(buffer), "%s", value);
            char* cursor = buffer;
            while (*cursor == '[' || *cursor == ' ') ++cursor;
            if (char* closeBracket = std::strchr(cursor, ']'))
                *closeBracket = '\0';

            /*
             * Split on ',' to mirror the ", " FormatMask joins with, which is
             * why no option string in a MultiSelect table may contain a comma.
             * An option named "Crust, filling" is written out intact and comes
             * back as two tokens, neither of which matches anything, so that
             * bit silently drops out of the mask on every load.
             */
            int   mask = 0;
            char* nextToken = nullptr;
            char* token = strtok_s(cursor, ",", &nextToken);
            while (token)
            {
                const int index = IndexOfOption(control, Trim(token));
                if (index >= 0)
                    mask |= (1 << index);
                token = strtok_s(nullptr, ",", &nextToken);
            }
            return mask;
        }

        /**
         * Writes one parsed value into the live Settings field the control
         * points at.
         *
         * A file people are invited to hand-edit is a trust boundary, so every
         * value is clamped or rejected rather than assumed sane.
         *
         * Nothing is returned and nothing is copied back: the assignments below
         * go through Control::value straight into the one Settings instance the
         * menu is drawing from, so the change is visible everywhere the moment
         * this returns.
         */
        void ApplyValue(const Control& control, const char* value)
        {
            switch (control.type)
            {
            case ControlType::Toggle:
                /*
                 * Recognise or leave alone, rather than storing the result of
                 * the comparison. Written the short way this was the one case
                 * in here that WROTE on a value it did not understand: every
                 * spelling but "true" and "1" stored false, so a hand-edited
                 * `pepperEnabled = TRUE` silently turned the setting off and
                 * the next autosave wrote that false back over the file. The
                 * user's intent was not merely misread, it was destroyed.
                 *
                 * The vocabulary is deliberately not widened past what Save
                 * emits plus the two numerals. Accepting "on" or "yes" here
                 * would make the reader disagree with the writer about what the
                 * format is, and a value this does not recognise is now skipped
                 * rather than misread, which is the outcome that matters.
                 */
                if (std::strcmp(value, "true") == 0 || std::strcmp(value, "1") == 0)
                    *static_cast<bool*>(control.value) = true;
                else if (std::strcmp(value, "false") == 0 || std::strcmp(value, "0") == 0)
                    *static_cast<bool*>(control.value) = false;
                break;

            /*
             * strtol/strtof with the end checked, not atoi/atof: those read
             * garbage as 0, which a slider then clamped to its minimum. A value
             * that isn't wholly a number is skipped, like an unknown toggle.
             */
            case ControlType::SliderInt:
            {
                char*      end    = nullptr;
                const long parsed = std::strtol(value, &end, 10);
                if (end != value && *end == '\0')
                    *static_cast<int*>(control.value) = Clamp(static_cast<int>(parsed),
                                                              static_cast<int>(control.minValue),
                                                              static_cast<int>(control.maxValue));
                break;
            }

            case ControlType::SliderFloat:
            {
                char*       end    = nullptr;
                const float parsed = std::strtof(value, &end);
                if (end != value && *end == '\0' && std::isfinite(parsed)) // "nan" parses: skipped too
                    *static_cast<float*>(control.value) = Clamp(parsed, control.minValue, control.maxValue);
                break;
            }

            case ControlType::Dropdown:
            {
                /*
                 * Accept the name as readily as the index, so editing the
                 * comment's wording into the value works.
                 */
                char*      end     = nullptr;
                const int  byName  = IndexOfOption(control, value);
                const long byIndex = std::strtol(value, &end, 10);
                const long index   = byName >= 0 ? byName : (end != value && *end == '\0' ? byIndex : -1);
                if (index >= 0 && index < control.optionCount)
                    *static_cast<int*>(control.value) = static_cast<int>(index);
                break;
            }

            case ControlType::MultiSelect:
                *static_cast<int*>(control.value) = ParseMask(control, value);
                break;

            case ControlType::Color:
                /*
                 * Deliberately nothing. A colour is a multi-line block, so Load
                 * handles it inline and never routes one here.
                 */
                break;

            case ControlType::Text:
            {
                /*
                 * Copied in, bounded by the control's own capacity rather than
                 * by anything about the line, and always terminated. `value`
                 * has already been trimmed and comment-stripped by Split, so
                 * what arrives is the name and nothing else.
                 *
                 * An empty value cannot reach here at all: Split rejects a line
                 * whose value is empty, which is what keeps `menuName = ` from
                 * blanking the title bar. A file wanting an empty name has to
                 * delete the line, and then the compiled-in default stands.
                 *
                 * Nothing re-filters the characters. The writer only ever emits
                 * what the field accepted, and a hand-edited '#' was already
                 * cut as a comment long before this point, so the worst a
                 * hostile file achieves is a name with an '=' in it, which is
                 * ugly on screen and harmless everywhere else.
                 */
                char*      destination = static_cast<char*>(control.value);
                const int  capacity    = control.capacity;
                if (destination && capacity > 0)
                {
                    std::snprintf(destination, static_cast<std::size_t>(capacity), "%s", value);
                }
                break;
            }

            case ControlType::Action:
                /*
                 * Deliberately nothing, and the one case here with no partner
                 * in WriteControl. Save writes no line for a button, so the
                 * only way one arrives is a hand-written `styleReset = 1`, and
                 * a file must not be able to press a button on load: the whole
                 * point of the reset is that the user asks for it.
                 *
                 * Written out rather than left to fall past the switch, because
                 * every other case here casts Control::value, and the next
                 * person to add a default branch would cast a null pointer and
                 * write through it.
                 */
                break;
            }
        }

        /**
         * Which of the three blocks a line belongs to.
         *
         * Shared rather than local to Load, because Describe tracks the same
         * three states over the same lines and a second enum spelled the same
         * way in another function would be a different type that only looks
         * identical.
         */
        enum class Section { Settings, Keybinds, Scripts };

        /**
         * Whether `key` is one of the five keys a colour block contains.
         *
         * The same five ApplyColorKey handles, and the two lists have to stay
         * in step. A key missing here closes the block a line early, so
         * Describe counts that stop as a setting in its own right and reports
         * a config as holding more settings than it does.
         *
         * @return  true when the key belongs to an open colour block
         */
        bool IsColorKey(const char* key)
        {
            return std::strcmp(key, "mode") == 0 ||
                   std::strcmp(key, "primary") == 0 ||
                   std::strcmp(key, "secondary") == 0 ||
                   std::strcmp(key, "tertiary") == 0 ||
                   std::strcmp(key, "speed") == 0;
        }

        /**
         * One line of an open colour block, where the keys are stop names
         * rather than control ids.
         *
         * The false return is the guard on an unterminated block. Nothing but a
         * line starting with '}' used to close the sub-state, so a hand-edited
         * file missing one brace read every remaining line as a stop: every
         * setting after that point kept its default, every keybind was lost,
         * and the file loaded without a murmur. Reporting the unknown key back
         * to the caller lets it close the block and handle the line normally,
         * which is what a reader of the file would assume happens anyway.
         *
         * @return  false when `key` is not one of the five keys a colour block
         *          contains, in which case nothing was written
         */
        bool ApplyColorKey(const Control& control, const char* key, const char* value)
        {
            ColorValue& color = *static_cast<ColorValue*>(control.value);

            if (std::strcmp(key, "mode") == 0)
            {
                /*
                 * The 4 is IM_ARRAYSIZE(COLOR_MODE_NAMES); it has to track the
                 * Clamp in WriteColor. A name that matches nothing leaves
                 * color.mode as it was rather than resetting it.
                 */
                for (int modeIndex = 0; modeIndex < 4; ++modeIndex)
                    if (std::strcmp(value, COLOR_MODE_NAMES[modeIndex]) == 0)
                        color.mode = modeIndex;
            }
            else if (std::strcmp(key, "primary") == 0)   ParseHex(value, color.primary);
            else if (std::strcmp(key, "secondary") == 0) ParseHex(value, color.secondary);
            else if (std::strcmp(key, "tertiary") == 0)  ParseHex(value, color.tertiary);
            else if (std::strcmp(key, "speed") == 0)
                color.speed = Clamp(static_cast<float>(std::atof(value)), 0.1f, 10.0f);
            else
                return false;

            return true;
        }

        /**
         * Reverses ImGui::GetKeyName by scanning the named-key range. Returns
         * 0 for anything it does not recognise, and Load drops the whole bind
         * when it does, so a key ImGui respells between versions unbinds
         * itself with no error.
         *
         * Names a key the keycap would refuse to capture are refused here too,
         * through the one predicate both sides share. Without that test this
         * scan was strictly more permissive than the UI, and `key = MouseLeft`
         * in a hand-edited file installed a bind that could not be removed by
         * hand: opening the editor to clear it meant clicking, and the click
         * was the key.
         */
        int KeyFromName(const char* name)
        {
            for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key)
                if (std::strcmp(ImGui::GetKeyName(static_cast<ImGuiKey>(key)), name) == 0)
                    return hotkeys::IsBindableKey(key) ? key : 0;
            return 0;
        }

        /**
         * Walks every Control on every tab in Tabs(), the flat array. Used only
         * for the header's settings count; the body below is written by walking
         * Categories() instead, and a Category covers a slice of that same flat
         * array. The two agree only while the slices between them cover it end
         * to end. Any tab left outside every slice is counted here and then
         * never written, so the file would advertise more settings than it
         * contains.
         *
         * Deliberately no counts in this paragraph. Tabs are appended to
         * defs.cpp faster than prose about them is reread, and a stale number
         * here is worse than no number: it tells a reader checking whether the
         * newest tab reaches the .cfg that it does not, which is the exact
         * orphaning this comment exists to warn about, so a healthy tree reads
         * as a confirmed bug. Count the tabs in defs.cpp, not here.
         *
         * The template parameter means `fn` can be any callable at all, most
         * often a lambda, and the compiler generates a copy of this loop with
         * the call inlined for each one. Nothing is allocated and there is no
         * interface to implement, which is the difference from passing a
         * Consumer in Java.
         *
         * @param fn  invoked once per control, with the table entry itself
         */
        template <typename Fn>
        void ForEachControl(Fn&& fn)
        {
            int tabCount = 0;
            const Tab* tabs = Tabs(tabCount);
            for (int tabIndex = 0; tabIndex < tabCount; ++tabIndex)
                for (int groupIndex = 0; groupIndex < tabs[tabIndex].groupCount; ++groupIndex)
                    for (int controlIndex = 0;
                         controlIndex < tabs[tabIndex].groups[groupIndex].controlCount; ++controlIndex)
                        fn(tabs[tabIndex].groups[groupIndex].controls[controlIndex]);
        }

        /* Bytes behind a saved control's value; 0 for an Action or a transient row, which no config holds. */
        std::size_t SavedSize(const Control& control)
        {
            if (control.transient)
                return 0;
            switch (control.type)
            {
            case ControlType::Toggle:      return sizeof(bool);
            case ControlType::SliderInt:
            case ControlType::Dropdown:
            case ControlType::MultiSelect: return sizeof(int);
            case ControlType::SliderFloat: return sizeof(float);
            case ControlType::Color:       return sizeof(ColorValue);
            case ControlType::Text:        return static_cast<std::size_t>(control.capacity);
            default:                       return 0;
            }
        }

        /*
         * Every saved control's compiled-in value, in ForEachControl order. Taken by the first LoadFile, which is
         * Panel::Init's right after BuildControls, before anything could change a value.
         */
        std::vector<unsigned char> compiledDefaults;

        void CaptureDefaults()
        {
            if (!compiledDefaults.empty())
                return;
            ForEachControl([](const Control& control)
                           {
                               const auto* bytes = static_cast<const unsigned char*>(control.value);
                               compiledDefaults.insert(compiledDefaults.end(), bytes, bytes + SavedSize(control));
                           });
        }

        /* A loaded file then sets only what it names: a key it leaves out was keeping the previous config's value. */
        void RestoreDefaults()
        {
            std::size_t offset = 0;
            ForEachControl([&](const Control& control)
                           {
                               const std::size_t size = SavedSize(control);
                               if (size)
                                   std::memcpy(control.value, compiledDefaults.data() + offset, size);
                               offset += size;
                           });
        }

        /* ------------------------------------------------- enumerating ---- */

        /**
         * A file's timestamp as "2026-08-09 14:32", in local time so it agrees
         * with the `# saved` line Save writes with GetLocalTime.
         *
         * A FILETIME is UTC, and the conversion to local time is a separate
         * call rather than a flag on the second one, which is the usual way to
         * end up displaying a config as saved an hour ago in the wrong
         * direction. Either call failing leaves a placeholder rather than a
         * plausible wrong date.
         */
        void FormatFileTime(const FILETIME& fileTime, char* out, int outSize)
        {
            FILETIME   local{};
            SYSTEMTIME when{};
            if (!FileTimeToLocalFileTime(&fileTime, &local) ||
                !FileTimeToSystemTime(&local, &when))
            {
                std::snprintf(out, outSize, "?");
                return;
            }
            std::snprintf(out, outSize, "%04d-%02d-%02d %02d:%02d", when.wYear, when.wMonth,
                          when.wDay, when.wHour, when.wMinute);
        }
    }

    bool SaveFile(const char* name);
    LoadResult LoadFile(const char* name);

    bool Save(const char* name)
    {
        if (aroundFileIo) aroundFileIo(true);
        const bool saved = SaveFile(name);
        if (aroundFileIo) aroundFileIo(false);
        return saved;
    }

    LoadResult Load(const char* name)
    {
        if (aroundFileIo) aroundFileIo(true);
        const LoadResult result = LoadFile(name);
        if (aroundFileIo) aroundFileIo(false);
        return result;
    }

    bool SaveFile(const char* name)
    {
        WCHAR path[MAX_PATH];
        if (!ConfigPath(path, name))
            return false;

        /*
         * Everything is written to a temporary file and moved over the real one
         * at the very end, so the previous config survives a crash, a full disk
         * or a killed process. Truncating the real file first, which is what
         * opening it "wb" does, means any failure from here on leaves a
         * half-written config that the reader then happily loads as a config
         * with most of its settings missing.
         *
         * ConfigPath reserved the four wide characters this suffix needs and
         * one more for its terminator, so the concatenation cannot be the
         * thing that overflows. The copy is two memcpys rather than a wide
         * printf because the `%s` conversion means a NARROW string to a wide
         * printf under conformance mode and a wide one without it: the same
         * source line reads a config path as two different types depending on
         * a compiler switch, and gets it wrong silently either way.
         */
        WCHAR             tempPath[MAX_PATH];
        const std::size_t pathChars = std::wcslen(path);
        std::memcpy(tempPath, path, pathChars * sizeof(WCHAR));
        std::memcpy(tempPath + pathChars, L".tmp", 5 * sizeof(WCHAR));

        /*
         * std::FILE* is a raw operating system handle, not an object with a
         * finaliser. Nothing closes it if this function returns early, so every
         * exit below has to reach the fclose at the bottom. The early return
         * here is safe only because it happens before the handle is valid.
         *
         * _wfopen_s, not fopen_s. The narrow one converts the name through the
         * process code page, which is the same mangling the A-form Win32 calls
         * do, so a wide path built correctly all the way down here would be
         * thrown away at the last step and the save would fail for exactly the
         * users this layer was widened for.
         *
         * The name is unlinked first and then created exclusively, rather than
         * opened "wb" over whatever is sitting there. "wb" follows a symlink
         * and writes through a hard link, so anything able to plant one at
         * <name>.cfg.tmp before a save would have this function truncate and
         * overwrite a file of its choosing, with content it largely dictates
         * through the settings. DeleteFileW drops the planted NAME without
         * touching what it pointed at, and the "x" makes the create fail rather
         * than follow anything that wins the race back into that slot.
         */
        std::FILE* file = nullptr;
        DeleteFileW(tempPath);
        if (_wfopen_s(&file, tempPath, L"wbx") != 0 || !file)
            return false;

        SYSTEMTIME now{};
        GetLocalTime(&now);

        /*
         * Actions are counted out, because WriteControl emits no line for one.
         * Counting every Control instead advertises one more setting in the
         * header than the body below contains, and that number is what the
         * config manager shows for a file nobody has opened, so nothing on
         * screen would contradict it.
         */
        int settingsCount = 0;
        ForEachControl([&](const Control& control)
                       {
                           if (control.type != ControlType::Action && !control.transient)
                               ++settingsCount;
                       });

        /*
         * The header is comments only, and Load skips every line starting with
         * '#', so none of it round-trips. In particular the build line is not a
         * schema version: nothing reads it and there is no migration path, so a
         * format change has to stay backward compatible by construction.
         */
        std::fprintf(file, "# VINTAGE config\n");
        std::fprintf(file, "# name      %s\n", name);
        std::fprintf(file, "# saved     %04d-%02d-%02d %02d:%02d\n", now.wYear, now.wMonth,
                     now.wDay, now.wHour, now.wMinute);
        std::fprintf(file, "# build     0.1.0\n");
        std::fprintf(file, "# contents  %d settings, %d keybinds, %d scripts\n\n", settingsCount,
                     hotkeys::Count(), ScriptCount());

        /*
         * Settings, in the menu's own shape.
         *
         * Walks Categories(), not Tabs(), so the nesting on disk matches the
         * sidebar exactly. The cost is that a tab missing from every Category
         * is never written, even though the settings count above counted it.
         */
        std::fprintf(file, "settings {\n");
        int categoryCount = 0;
        const Category* categories = Categories(categoryCount);
        for (int categoryIndex = 0; categoryIndex < categoryCount; ++categoryIndex)
        {
            std::fprintf(file, "\n");
            Indent(file, 1);
            std::fprintf(file, "%s {\n", categories[categoryIndex].name);

            for (int tabIndex = 0; tabIndex < categories[categoryIndex].tabCount; ++tabIndex)
            {
                const Tab& tab = categories[categoryIndex].tabs[tabIndex];
                if (tab.groupCount == 0)
                    continue;

                Indent(file, 2);
                std::fprintf(file, "%s {\n", tab.name);

                for (int groupIndex = 0; groupIndex < tab.groupCount; ++groupIndex)
                {
                    const Group& group = tab.groups[groupIndex];
                    Indent(file, 3);
                    std::fprintf(file, "%s {\n", group.title);
                    for (int controlIndex = 0; controlIndex < group.controlCount; ++controlIndex)
                        if (!group.controls[controlIndex].transient)
                            WriteControl(file, 4, group.controls[controlIndex]);
                    Indent(file, 3);
                    std::fprintf(file, "}\n");
                }

                Indent(file, 2);
                std::fprintf(file, "}\n");
            }

            Indent(file, 1);
            std::fprintf(file, "}\n");
        }
        std::fprintf(file, "}\n\n");

        /* Keybinds. */
        std::fprintf(file, "keybinds {\n");
        if (hotkeys::Count() == 0)
        {
            Indent(file, 1);
            std::fprintf(file, "# none bound\n");
        }
        for (int hotkeyIndex = 0; hotkeyIndex < hotkeys::Count(); ++hotkeyIndex)
        {
            const Hotkey* hotkey = hotkeys::At(hotkeyIndex);
            if (!hotkey || !hotkey->control || hotkey->key == 0)
                continue;

            /*
             * `set` goes through hotkeys::DescribeValue, which is a human
             * readable formatter rather than a serialiser, and Load reads it
             * back per control type: Toggle expects the literal "on", Dropdown
             * expects an exact option name, everything else goes through atof.
             * So renaming a Dropdown option string makes every keybind that
             * targeted it load back as index 0.
             *
             * MultiSelect is the one type that cannot go through it at all.
             * DescribeValue formats a mask as "3 selected", a COUNT, which is
             * the right thing on screen and unreadable as data: the loader used
             * to run atof over it and store 3, quietly repointing the hotkey at
             * bits 0 and 1. FormatMask writes the same bracketed option list
             * the settings block uses instead, and the loader's MultiSelect
             * case reads it back with ParseMask. DescribeValue is left alone,
             * because a picker chip reading "[Keybinds, Damage, Radar]" is a
             * worse answer to the question it is asked.
             */
            char described[160];
            if (hotkey->control->type == ControlType::MultiSelect)
                FormatMask(*hotkey->control, static_cast<int>(hotkey->activeValue),
                           described, sizeof(described));
            else
                hotkeys::DescribeValue(*hotkey, described, sizeof(described));

            /*
             * 256 because `described` alone can be 159 characters now. Load's
             * matching setName buffer has to stay at least this wide or a long
             * option list comes back clipped.
             */
            char body[256];
            std::snprintf(body, sizeof(body), "{ key = %s, mode = %s, set = %s }",
                          ImGui::GetKeyName(static_cast<ImGuiKey>(hotkey->key)),
                          HOTKEY_MODE_NAMES[static_cast<int>(hotkey->mode)], described);
            WriteAssignment(file, 1, hotkey->control->id, body, hotkey->control->label);
        }
        std::fprintf(file, "}\n\n");

        /*
         * Scripts, keyed by filename rather than by control id, which is why
         * Load has to test for this section before it reaches FindControl.
         */
        std::fprintf(file, "scripts {\n");
        for (int scriptIndex = 0; scriptIndex < ScriptCount(); ++scriptIndex)
        {
            const bool* loaded = ScriptLoaded(scriptIndex);
            WriteAssignment(file, 1, ScriptName(scriptIndex),
                            (loaded && *loaded) ? "loaded" : "idle", nullptr);
        }
        std::fprintf(file, "}\n");

        /*
         * fclose is where a full disk actually reports itself: fprintf buffers,
         * so the failing write is usually the flush that happens here. Ignoring
         * it and moving the temp into place anyway would publish exactly the
         * truncated file this whole dance exists to prevent.
         */
        if (std::fclose(file) != 0)
        {
            DeleteFileW(tempPath);
            return false;
        }

        /*
         * MOVEFILE_REPLACE_EXISTING because the destination normally exists.
         * The move is the commit point: before it the old config is whole,
         * after it the new one is, and there is no moment where a reader can
         * see a partial file.
         */
        if (!MoveFileExW(tempPath, path, MOVEFILE_REPLACE_EXISTING))
        {
            DeleteFileW(tempPath);
            return false;
        }
        return true;
    }

    /**
     * Reads the file back into the live Settings.
     *
     * Called mid-frame from the LOAD button in Panel::DrawConfigManager, which
     * is after this frame's hotkeys::Apply, after theme::SetAccent has already
     * resolved this frame's accent colour, and after the tab content behind
     * the modal was submitted. So every control drawn before the modal shows
     * the previous config's values for one frame, and a newly loaded accent
     * only takes effect on the next. That is invisible today only because the
     * modal covers the stale rows: move the LOAD button anywhere earlier in the
     * frame and the panel visibly shows two configs at once.
     *
     * Nothing is touched before the file is open, so a NotFound or an
     * Unreadable leaves the live Settings and the bind set exactly as they
     * were. A file that opens but declares no `keybinds` section leaves the
     * bind set alone too: the wipe is armed by that header rather than by the
     * open, so a settings-only config no longer unbinds everything.
     */
    LoadResult LoadFile(const char* name)
    {
        CaptureDefaults();

        WCHAR path[MAX_PATH];
        if (!ConfigPath(path, name))
            return LoadResult::NotFound;

        std::FILE* file = nullptr;
        if (_wfopen_s(&file, path, L"rb") != 0 || !file)
        {
            /*
             * Two very different situations wear the same failed fopen: a name
             * nobody has saved yet, which is routine, and a config that is
             * there but locked, read-protected or on a disconnected drive,
             * which is worth telling the user about. The attribute query is
             * what separates them.
             */
            return GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES
                       ? LoadResult::NotFound
                       : LoadResult::Unreadable;
        }

        RestoreDefaults(); // after the open: a file that isn't there still changes nothing

        Section        section = Section::Settings;
        char           legacyBodyAimWhen[256] = {}; // moved settings, applied after the file (below)
        bool           legacyRemoveSpread = false, legacyRemoveSpreadSeen = false, removeSpreadBindTaken = false;
        std::vector<std::string> legacySpreadOn, ownGroups, overrideOff; // weapon groups: Remove spread on, Own settings on,
                                                                         // the old per-weapon Damage override off
        bool           newRemoveSpreadSeen = false, newBodyAimWhenSeen = false; // the new rows: they win over the old ones
        bool           legacySkyboxColor = false, legacySkyboxSeen = false, newSkyboxColorSeen = false; // left World adjustment
        bool           legacyFastNades = false, legacyFastNadesSeen = false, newFastNadesSeen = false; // three rows made one
        std::vector<std::pair<std::string, std::string>> sharedDistortion; // "Mode", "Range", "Speed" and their values, and
        bool           newDistortionSeen = false;                          // whether the file has the other tabs' own ones
        const Control* colorControl = nullptr;

        /*
         * Loading replaces the bind set rather than merging into it, so
         * anything the file does not mention ends up unbound. That wipe is
         * armed by the `keybinds` header below and not by opening the file,
         * which is the difference between "this config declares no binds" and
         * "this file declares nothing at all".
         *
         * Reading it eagerly made those two the same event, and the asymmetry
         * that produced was the bug: settings merge by omission, because
         * ApplyValue simply never runs for a key the file leaves out, while
         * binds were destroyed by omission. A comments-only file therefore
         * left every setting alone and annihilated all 32 hotkeys, and Load
         * still returned Ok. Nothing in the format had to change to fix it:
         * Save already writes the `keybinds {` header even with nothing bound,
         * so a config that means "no binds" is distinguishable from one that
         * says nothing on the subject.
         */
        bool wipedBinds = false;

        /*
         * One line at a time into one fixed buffer, reused for every line in
         * the file. ReadLine truncates an over-long line rather than delivering
         * it in pieces, so no tail fragment is ever parsed as a line: only the
         * first 511 characters of such a line are seen, and the '#' of a
         * commented-out block cannot be left behind on a piece that then reads
         * as a live assignment.
         */
        char line[512];
        while (ReadLine(file, line, sizeof(line)))
        {
            char* text = Trim(line);
            if (*text == '#' || *text == '\0')
                continue;

            /*
             * A whole-line test on the raw trimmed line, run before the line is
             * ever split on '=', so a section header is recognised with or
             * without its brace. It has to be the whole line: see IsSection for
             * what a prefix test costs.
             *
             * Each branch also closes any colour block still open. A header is
             * as final an end to one as the '}' handler below, and without this
             * an accentColor block whose brace was lost swallowed the keys of
             * whatever section came next.
             */
            if (IsSection(text, "settings"))
            {
                section      = Section::Settings;
                colorControl = nullptr;
                continue;
            }
            if (IsSection(text, "keybinds"))
            {
                /*
                 * Downward, because hotkeys::Remove fills the hole by moving
                 * the tail element into it: going upward would skip every bind
                 * that got swapped into an already-visited slot and leave half
                 * the old configuration alive. Remove also writes an engaged
                 * Hold hotkey's saved `previousValue` back to its control, so
                 * this mutates Settings, which is safe here because the file's
                 * own settings are applied as they are read.
                 *
                 * Guarded, so a second `keybinds` header in one file cannot eat
                 * the binds parsed under the first.
                 */
                if (!wipedBinds)
                {
                    for (int hotkeyIndex = hotkeys::Count() - 1; hotkeyIndex >= 0; --hotkeyIndex)
                        if (const Hotkey* hotkey = hotkeys::At(hotkeyIndex))
                            hotkeys::Remove(hotkey->control, false); // the file's settings, just loaded, win
                    wipedBinds = true;
                }
                section      = Section::Keybinds;
                colorControl = nullptr;
                continue;
            }
            if (IsSection(text, "scripts"))
            {
                section      = Section::Scripts;
                colorControl = nullptr;
                continue;
            }

            /*
             * The ordinary way a colour block ends. The other two are an
             * unrecognised key below and a section header above, both guards
             * for a file whose closing brace was lost.
             */
            if (*text == '}')
            {
                colorControl = nullptr;   /* Closes a colour block, or a section. */
                continue;
            }

            char* key = nullptr;
            char* value = nullptr;
            if (!Split(text, &key, &value))
                continue;

            /*
             * The order of the four branches below is load-bearing. The colour
             * block comes first because its keys are stop names (mode, primary,
             * speed) that would otherwise be looked up as control ids, and the
             * Scripts section comes before FindControl because script names
             * like peek_assist.lua are not control ids and would fall straight
             * out of the `if (!control) continue` below, so script state would
             * quietly stop persisting.
             */

            /*
             * Inside a colour block the keys are stop names, not control ids. A
             * key that is none of the five a block contains means the block
             * lost its closing brace, so it is closed here and the line then
             * falls through to be handled as the ordinary line it plainly is.
             * Swallowing it instead costs every remaining line in the file.
             */
            if (colorControl)
            {
                if (ApplyColorKey(*colorControl, key, value))
                    continue;
                colorControl = nullptr;
            }

            if (section == Section::Scripts)
            {
                for (int scriptIndex = 0; scriptIndex < ScriptCount(); ++scriptIndex)
                    if (std::strcmp(ScriptName(scriptIndex), key) == 0)
                        if (bool* loaded = ScriptLoaded(scriptIndex))
                            *loaded = (std::strcmp(value, "loaded") == 0);
                continue;
            }

            // settings that moved (2026-12-20): carried over once the file is read, below
            const std::size_t keyLength = std::strlen(key);
            if (section != Section::Keybinds)
            {
                newSkyboxColorSeen  |= std::strcmp(key, "skyboxColorOn") == 0;
                newDistortionSeen   |= std::strcmp(key, "antiAimFakeWalkDistortMode") == 0;
                if (std::strcmp(key, "distortMode") == 0 || std::strcmp(key, "distortRange") == 0 || std::strcmp(key, "distortSpeed") == 0)
                    sharedDistortion.emplace_back(key + std::strlen("distort"), value); // Global's now: read as usual below too
                newFastNadesSeen    |= std::strcmp(key, "nadeFast") == 0;
                if (std::strcmp(key, "nadeFastThrow") == 0 || std::strcmp(key, "nadeFastSwap") == 0
                    || std::strcmp(key, "nadeSkipDraw") == 0)
                {
                    legacyFastNadesSeen = true;
                    legacyFastNades |= std::strcmp(value, "true") == 0 || std::strcmp(value, "1") == 0; // as ApplyValue reads a toggle
                }
                if (std::strcmp(key, "worldAdjustment") == 0)
                {
                    legacySkyboxSeen  = true;
                    legacySkyboxColor = std::strstr(value, "Skybox colour") != nullptr;
                }
                newRemoveSpreadSeen |= std::strcmp(key, "removeSpread") == 0;
                newBodyAimWhenSeen  |= std::strncmp(key, "rage", 4) == 0 && keyLength > 11
                                       && std::strcmp(key + keyLength - 11, "BodyAimWhen") == 0;
            }
            if (section != Section::Keybinds && std::strcmp(key, "bodyAimWhen") == 0)
            {
                std::snprintf(legacyBodyAimWhen, sizeof(legacyBodyAimWhen), "%s", value);
                continue;
            }
            if (section != Section::Keybinds && std::strncmp(key, "rage", 4) == 0 && keyLength > 12
                && std::strcmp(key + keyLength - 12, "RemoveSpread") == 0)
            {
                legacyRemoveSpreadSeen = true;
                if (std::strcmp(value, "true") == 0 || std::strcmp(value, "1") == 0) // as ApplyValue reads a toggle
                    legacySpreadOn.emplace_back(key, keyLength - 12);
                continue;
            }
            // the old per-weapon switch for Damage override: off, that weapon didn't override (its amount, kept at the
            // slider's old minimum of 1, now would: the key alone switches every weapon with an amount)
            if (section != Section::Keybinds && std::strncmp(key, "rage", 4) == 0 && keyLength > 14
                && std::strcmp(key + keyLength - 14, "DamageOverride") == 0)
            {
                if (std::strcmp(value, "false") == 0 || std::strcmp(value, "0") == 0)
                    overrideOff.emplace_back(key, keyLength - 14);
                continue;
            }
            // which groups used their own settings (Remove spread counted only from those, and Default)
            if (section != Section::Keybinds && std::strncmp(key, "rage", 4) == 0 && keyLength > 8
                && std::strcmp(key + keyLength - 8, "Override") == 0 && (std::strcmp(value, "true") == 0 || std::strcmp(value, "1") == 0))
                ownGroups.emplace_back(key, keyLength - 8);

            // a bind on a row that moved goes to where it is now (Body aim when: Default's, the one most use)
            const char* lookup = key;
            if (section == Section::Keybinds)
            {
                if (std::strcmp(key, "bodyAimWhen") == 0)
                    lookup = "rageDefaultBodyAimWhen";
                else if (std::strncmp(key, "rage", 4) == 0 && keyLength > 12 && std::strcmp(key + keyLength - 12, "RemoveSpread") == 0)
                {
                    // only a bind that did something: Default's, or a group with its own settings (settings come first
                    // in the file, so those are known), and the first such one
                    const std::string group(key, keyLength - 12);
                    const bool used = group == "rageDefault" || std::find(ownGroups.begin(), ownGroups.end(), group) != ownGroups.end();
                    if (!used || removeSpreadBindTaken)
                        continue;
                    removeSpreadBindTaken = true;
                    lookup = "removeSpread";
                }
            }
            const Control* control = FindControl(lookup);
            if (!control)
                continue;

            if (section == Section::Keybinds)
            {
                /*
                 * Neither a button nor a colour can be bound. A hotkey works by
                 * reading the value a control points at and writing it back; an
                 * Action points at nothing, and a Color points at a whole
                 * ColorValue block that will not fit through the hotkey's one
                 * float slot. Save never writes either bind, and menu.cpp
                 * refuses a Color row before the bind editor is ever opened, so
                 * the only way one arrives is a hand-edited file, and it is
                 * dropped here exactly the way an unrecognised control id is.
                 *
                 * Color belongs in this test as much as Action does, and
                 * leaving it out was the bug: hotkeys::ReadValue and WriteValue
                 * name both, so either one that got past this is inert rather
                 * than a null dereference on every frame of Apply, but the
                 * Hotkey still exists. It takes one of the 32 slots, draws a
                 * keycap on a row the manager believes cannot carry one, and
                 * counts towards the conflict tally, all for a key that does
                 * nothing.
                 */
                if (control->type == ControlType::Action ||
                    control->type == ControlType::Color ||
                    control->type == ControlType::Text)
                    continue;

                /* Shared with Describe, so the two agree on what a bind is. */
                char keyName[32];
                char modeName[16];
                char setName[256];
                if (!SplitBind(value, keyName, modeName, setName))
                    continue;

                const int keyCode = KeyFromName(Trim(keyName));
                if (keyCode == 0)
                    continue;

                Hotkey* hotkey = hotkeys::FindOrCreate(control);
                if (!hotkey)
                    continue;
                hotkey->key  = keyCode;
                hotkey->mode = (std::strcmp(Trim(modeName), "Toggle") == 0) ? HotkeyMode::Toggle
                                                                            : HotkeyMode::Hold;

                /*
                 * `set` is written in the control's own words, so it reads back
                 * the same way rather than as a bare number. Toggle and
                 * Dropdown are the inverse of hotkeys::DescribeValue and have
                 * to stay in step with it, which is why renaming a Dropdown
                 * option string is a persistence change and not a wording
                 * change. MultiSelect deliberately is NOT: Save writes it with
                 * FormatMask precisely because DescribeValue's "3 selected"
                 * cannot be inverted at all.
                 */
                char* described = Trim(setName);
                switch (control->type)
                {
                case ControlType::Toggle:
                    hotkey->activeValue = (std::strcmp(described, "on") == 0) ? 1.0f : 0.0f;
                    break;
                case ControlType::Dropdown:
                {
                    const int index = IndexOfOption(*control, described);
                    hotkey->activeValue = static_cast<float>(index >= 0 ? index : 0);
                    break;
                }
                case ControlType::MultiSelect:
                    hotkey->activeValue = static_cast<float>(ParseMask(*control, described));
                    break;
                default:
                    /*
                     * Clamped for the same reason ApplyValue clamps: `set` is a
                     * number straight off disk. Unclamped it reaches
                     * hotkeys::WriteValue, where a SliderFloat stores it whole
                     * and a SliderInt narrows it with a static_cast<int> that
                     * is undefined behaviour for NaN and for anything past
                     * INT_MAX. ClampValue puts `set = nan` on the slider floor.
                     */
                    hotkey->activeValue =
                        hotkeys::ClampValue(*control, static_cast<float>(std::atof(described)));
                    break;
                }
                continue;
            }

            /*
             * Opens the sub-state only if the value really was a brace, so a
             * colour someone collapsed onto one line by hand is skipped rather
             * than misparsed, and the lines after it keep being read as
             * ordinary settings.
             */
            if (control->type == ControlType::Color)
            {
                if (std::strchr(value, '{'))
                    colorControl = control;
                continue;
            }

            ApplyValue(*control, value);
        }

        std::fclose(file);

        // A config from before these settings moved: Remove spread was per weapon (on for any weapon: on for all),
        // Body aim when one global row (now one per weapon, each given the old choice). A newer file has neither line
        if (legacyFastNadesSeen && !newFastNadesSeen)
            if (const Control* control = FindControl("nadeFast"))
                ApplyValue(*control, legacyFastNades ? "true" : "false");
        // Distortion was one card for every condition: each tab starts from it (2026-12-24)
        if (!newDistortionSeen)
            for (const auto& [name, value] : sharedDistortion)
                for (const char* prefix : { "antiAimFakeWalkDistort", "antiAimCrouchDistort" })
                    if (const Control* control = FindControl((prefix + name).c_str()))
                        ApplyValue(*control, value.c_str());
        if (legacySkyboxSeen && !newSkyboxColorSeen)
            if (const Control* control = FindControl("skyboxColorOn"))
                ApplyValue(*control, legacySkyboxColor ? "true" : "false");
        for (const std::string& group : legacySpreadOn)
            legacyRemoveSpread |= group == "rageDefault"
                                  || std::find(ownGroups.begin(), ownGroups.end(), group) != ownGroups.end();
        for (const std::string& group : overrideOff)
            if (const Control* control = FindControl((group + "DamageOverrideAmount").c_str()))
                ApplyValue(*control, "0");
        // off as well as on: left alone, the config loaded before this one decided it (and autosave wrote that here)
        if (legacyRemoveSpreadSeen && !newRemoveSpreadSeen)
            if (const Control* control = FindControl("removeSpread"))
                ApplyValue(*control, legacyRemoveSpread ? "true" : "false");
        if (legacyBodyAimWhen[0] && !newBodyAimWhenSeen)
        {
            static const char* const WEAPON_PREFIXES[] = { "rageDefault", "ragePistols", "rageHeavyPistols", "rageRifles",
                "rageAwp", "rageScout", "rageAutoSnipers", "rageSmgs", "rageHeavys", "rageShotguns" };
            for (const char* prefix : WEAPON_PREFIXES)
            {
                char id[64];
                std::snprintf(id, sizeof(id), "%sBodyAimWhen", prefix);
                if (const Control* control = FindControl(id))
                    ApplyValue(*control, legacyBodyAimWhen);
            }
        }
        return LoadResult::Ok;
    }

    /**
     * Counts what a config holds without touching a single live value.
     *
     * The loop below is Load's with every assignment taken out: the same
     * ReadLine, the same whole-line comment test, the same section tests, the
     * same colour sub-state and the same SplitBind, so a line Load would reject
     * for its SHAPE is a line this does not count either. Keeping the two in
     * step matters more than it looks, because these numbers are shown beside a
     * config the user has NOT opened: a count that disagrees with what Load
     * would really read is a lie the user has no way to check.
     *
     * The agreement is about shape and not about ownership. A settings line
     * naming a control this build does not have is still counted, deliberately,
     * for the reason in the next paragraph; a keybind line is the one place the
     * two go further, because a bind's key name means the same thing in every
     * build while a control id does not.
     *
     * Nothing here consults the defs tables. Routing keys through FindControl
     * would make this "settings the running build recognises" rather than
     * "settings this file holds", so a config written by a build with one more
     * control would be reported as smaller than it is, and ApplyValue is the
     * one thing that must not run at all.
     *
     * The counts live in a local until the end so that a failure leaves the
     * caller's Summary exactly as it was, which is what lets a manager keep
     * showing the previous config's figures when a file will not open.
     */
    bool Describe(const char* name, Summary& out)
    {
        WCHAR path[MAX_PATH];
        if (!ConfigPath(path, name))
            return false;

        std::FILE* file = nullptr;
        if (_wfopen_s(&file, path, L"rb") != 0 || !file)
            return false;

        /* The braces zero every field; a Summary has no constructor. */
        Summary tally{};

        Section section      = Section::Settings;
        bool    inColorBlock = false;

        char line[512];
        while (ReadLine(file, line, sizeof(line)))
        {
            char* text = Trim(line);
            if (*text == '#' || *text == '\0')
                continue;

            /* Each header closes an open colour block, exactly as Load's does. */
            if (IsSection(text, "settings")) { section = Section::Settings; inColorBlock = false; continue; }
            if (IsSection(text, "keybinds")) { section = Section::Keybinds; inColorBlock = false; continue; }
            if (IsSection(text, "scripts"))  { section = Section::Scripts;  inColorBlock = false; continue; }

            if (*text == '}')
            {
                inColorBlock = false;   /* Closes a colour block, or a section. */
                continue;
            }

            char* key   = nullptr;
            char* value = nullptr;
            if (!Split(text, &key, &value))
                continue;

            /*
             * A colour is one setting, not the four or five lines it occupies,
             * so its stops are swallowed here. An unrecognised key means the
             * block lost its closing brace: close it and let the line be
             * counted as the ordinary assignment it plainly is, rather than
             * eating the rest of the file the way an unguarded sub-state does.
             */
            if (inColorBlock)
            {
                if (IsColorKey(key))
                    continue;
                inColorBlock = false;
            }

            switch (section)
            {
            case Section::Settings:
                ++tally.settings;

                /*
                 * A value carrying '{' opens the block, which is Load's test
                 * once it already knows the control is a Color. Only reachable
                 * from this case, and that matters: a keybind's value is a
                 * braced body too, and opening a colour block on one would
                 * swallow every bind after it and report none.
                 */
                if (std::strchr(value, '{'))
                    inColorBlock = true;
                break;

            case Section::Keybinds:
            {
                /*
                 * Structure-checked, unlike the settings tally, because a bind
                 * line has a shape an assignment does not. Counting every line
                 * here let a file of a thousand junk entries advertise a
                 * thousand keybinds in the pane the user is asked to trust
                 * while judging a stranger's config, and a load then installed
                 * none of them.
                 *
                 * Still no FindControl. Routing ids through the defs tables
                 * would make this "binds the running build recognises" rather
                 * than "binds this file holds", which is the version-skew trap
                 * the preamble above exists to avoid. A key NAME is different
                 * in kind from a control id: a bind naming a key no build knows,
                 * or one the menu refuses to bind, is not a bind anywhere, so
                 * asking costs nothing and it is what Load asks one line later.
                 */
                char keyName[32];
                char modeName[16];
                char setName[256];
                if (SplitBind(value, keyName, modeName, setName) &&
                    KeyFromName(Trim(keyName)) != 0)
                    ++tally.hotkeys;
                break;
            }

            case Section::Scripts:
                ++tally.scripts;
                if (std::strcmp(value, "loaded") == 0)
                    ++tally.loaded;
                break;
            }
        }

        std::fclose(file);
        out = tally;
        return true;
    }

    int List(Entry* out, int maxCount)
    {
        if (!out || maxCount <= 0)
            return 0;

        /*
         * 0 is refused for the reason ConfigPath refuses it: a bare "*.cfg"
         * searches the process working directory, so a broken module path
         * would list a completely unrelated set of files as this build's
         * configs.
         *
         * Six wide characters are needed for "*.cfg" and its terminator, and
         * the pattern is built by hand rather than with a wide printf for the
         * `%s` reason spelled out in Save.
         */
        WCHAR     pattern[MAX_PATH];
        const int directoryLength = ModuleDirectory(pattern);
        if (directoryLength == 0 || MAX_PATH - directoryLength < 6)
            return 0;
        std::memcpy(pattern + directoryLength, L"*.cfg", 6 * sizeof(WCHAR));

        /*
         * FindFirstFileW opens a search that has to be closed with FindClose,
         * exactly like the FILE* above: there is no iterator protocol here and
         * nothing tidies up on the way out of scope, so every exit below closes
         * it by hand. An empty directory is reported as a failed open rather
         * than as an empty sequence.
         */
        WIN32_FIND_DATAW found{};
        HANDLE           search = FindFirstFileW(pattern, &found);
        if (search == INVALID_HANDLE_VALUE)
            return 0;

        /*
         * A do-while, because FindFirstFileW has already produced the first
         * result: testing before the body would throw it away. Every `continue`
         * below therefore lands on FindNextFileW and advances, which is what
         * makes skipping an entry safe. Rewriting this as a `while` with the
         * advance at the bottom of the body turns each of those into an
         * infinite loop.
         */
        int count = 0;
        do
        {
            if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                continue;

            /*
             * The pattern is not trusted to have matched what it looks like it
             * matched. A three-character extension in a Win32 wildcard also
             * matches longer ones through the 8.3 short name, so "*.cfg" finds
             * "notes.cfgbackup" too. The tail is checked properly here.
             */
            const int fileNameLength = static_cast<int>(std::wcslen(found.cFileName));
            const int nameLength     = fileNameLength - 4;
            if (nameLength <= 0 || _wcsicmp(found.cFileName + nameLength, L".cfg") != 0)
                continue;

            /*
             * The other place the two encodings meet, narrowing this time. The
             * stem is converted with an explicit length rather than -1, so no
             * terminator is written and the last byte of the field is held back
             * for the one written by hand below.
             *
             * This is also the length check, and it has to be, because it can
             * no longer be done by counting characters first: UTF-8 spells a
             * character outside ASCII in two to four bytes, so a stem of 40
             * wide characters can need 120 bytes of Entry::name. Asking
             * WideCharToMultiByte for exactly the room there is makes it return
             * 0 when the answer will not fit, which lands on the same skip as a
             * filename that will not convert at all. Testing nameLength against
             * the field size instead would pass a name that then overflows it.
             *
             * A config skipped here is one the manager cannot show, and so
             * cannot select or delete. That is the same bound ConfigPath
             * enforces on the way in, so nothing this build could have written
             * reaches it: only a .cfg dropped into the directory by hand.
             *
             * WC_ERR_INVALID_CHARS for the same reason ConfigPath passes
             * MB_ERR_INVALID_CHARS. NTFS permits a filename holding an unpaired
             * surrogate, which has no UTF-8 spelling; without the flag it is
             * replaced with U+FFFD and the conversion reports success, so the
             * manager would show a row whose name widens back to a file that is
             * not there. Every button on that row would then fail for a reason
             * the user cannot see. Skipping it is the honest answer.
             */
            Entry     entry{};
            const int nameBytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                                      found.cFileName, nameLength, entry.name,
                                                      static_cast<int>(sizeof(entry.name)) - 1,
                                                      nullptr, nullptr);
            if (nameBytes <= 0)
                continue;
            entry.name[nameBytes] = '\0';
            entry.bytes = (static_cast<unsigned long long>(found.nFileSizeHigh) << 32) |
                          found.nFileSizeLow;
            FormatFileTime(found.ftLastWriteTime, entry.modified, sizeof(entry.modified));

            /*
             * Insertion sort, newest first, straight into the caller's array,
             * so nothing is allocated and no second pass is needed. `modified`
             * is its own sort key: a fixed-width year-first timestamp compares
             * as text in the same order it compares as time, which is the one
             * good reason to prefer that layout. Two configs saved in the same
             * minute compare equal and keep the order the directory gave them.
             */
            int position = count;
            while (position > 0 && std::strcmp(out[position - 1].modified, entry.modified) < 0)
                --position;
            if (position >= maxCount)
                continue;

            for (int shift = (count < maxCount ? count : maxCount - 1); shift > position; --shift)
                out[shift] = out[shift - 1];
            out[position] = entry;
            if (count < maxCount)
                ++count;
        }
        while (FindNextFileW(search, &found));

        FindClose(search);
        return count;
    }

    bool Exists(const char* name)
    {
        WCHAR path[MAX_PATH];
        if (!ConfigPath(path, name))
            return false;

        const DWORD attributes = GetFileAttributesW(path);
        return attributes != INVALID_FILE_ATTRIBUTES &&
               (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
    }

    bool Install(const char* name, const char* const* pieces, size_t count)
    {
        WCHAR path[MAX_PATH];
        if (!ConfigPath(path, name) || Exists(name))
            return false;
        // into <name>.cfg.tmp first, then moved over, as saves do: a crash mid-write must not leave half a config
        // (memcpy, not swprintf's %s: see SaveFile. ConfigPath leaves room for the four characters)
        WCHAR tempPath[MAX_PATH];
        const std::size_t pathChars = std::wcslen(path);
        std::memcpy(tempPath, path, pathChars * sizeof(WCHAR));
        std::memcpy(tempPath + pathChars, L".tmp", 5 * sizeof(WCHAR));
        DeleteFileW(tempPath); // and "x": like SaveFile, never write through a link planted at the .tmp name
        std::FILE* file = nullptr;
        if (_wfopen_s(&file, tempPath, L"wbx") != 0 || !file)
            return false;
        bool written = true;
        for (size_t i = 0; i < count; ++i)
            written &= std::fputs(pieces[i], file) >= 0;
        written &= std::fclose(file) == 0;
        written = written && MoveFileExW(tempPath, path, 0); // 0: never over a default.cfg that appeared meanwhile
        if (!written)
            _wremove(tempPath);
        return written;
    }

    /**
     * Deletes one config, refusing exactly the names ConfigPath refuses.
     *
     * The file is all this touches. The name the Panel is currently showing as
     * the active config lives in menu.cpp and is not visible from here, so
     * deleting the config that name refers to leaves the Panel pointing at a
     * file that no longer exists: a following Save recreates it, and a
     * following Load returns NotFound. Whoever calls this owns that decision,
     * because only they know what the Panel is displaying.
     */
    bool Remove(const char* name)
    {
        WCHAR path[MAX_PATH];
        if (!ConfigPath(path, name))
            return false;
        return DeleteFileW(path) != 0;
    }
}
