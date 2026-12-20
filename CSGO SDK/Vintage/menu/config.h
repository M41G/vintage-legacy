#pragma once

/**
 * The .cfg persistence interface, and nothing else. Every call takes a bare
 * config name rather than a path: config.cpp decides the on-disk location
 * (next to the host executable) and owns the format in both directions.
 *
 * Six calls, in two kinds. Save and Load move the whole live state to and
 * from disk. List, Exists, Remove and Describe are about the files themselves
 * and change no setting the menu is drawing from: Describe in particular reads
 * a config and only counts what is in it, which is what lets a manager say
 * something true about a config the user has merely SELECTED without applying
 * it to the menu behind the dialog.
 *
 * This is the published interface; config.cpp is the body. C++ has no import,
 * so a file that wants to save or load writes #include "config.h" and the
 * preprocessor pastes the text of this file in at that point. The declarations
 * below are enough for the compiler to check a call, and the linker matches
 * them up with the definitions in config.cpp afterwards.
 *
 * Every call reports what it did, so a caller can tell a config that is not
 * there from one it was not allowed to read, and a save that landed from one
 * that never opened its file. Nothing here forces a caller to look: the return
 * values exist so a config manager can say something useful, not so that
 * ignoring them breaks anything.
 *
 * Owns no format description, no path construction and no dirty tracking, and
 * knows nothing about which config the menu currently considers active. The
 * rows a config manager shows are built from List below, which reports what is
 * on disk and never which of those the menu is holding.
 */
namespace menu::config
{
    /**
     * What Load did with the file.
     *
     * NotFound also covers a name Load refused to turn into a path at all,
     * because from the caller's side the two are the same event: nothing was
     * read and nothing was changed.
     *
     * `enum class` keeps the names scoped, so it is LoadResult::Ok and never a
     * bare Ok, and the enum will not quietly convert itself to an int the way
     * a plain C enum does.
     */
    enum class LoadResult { Ok, NotFound, Unreadable };

    /**
     * Longest config name this system will create or report, terminator
     * included.
     *
     * One number rather than two, because the two have to agree: Save refuses
     * a name that will not fit, so a config that exists can always be listed,
     * and therefore always be selected and deleted. Raise it and Entry::name
     * grows with it automatically.
     */
    constexpr int MAX_CONFIG_NAME = 64;

    /**
     * One config found beside the host executable, as List reports it.
     *
     * Plain character arrays rather than pointers, so an Entry owns its own
     * text and stays readable after List returns. Nothing here is allocated
     * and nothing has to be freed: an Entry can be copied, stored in an array
     * or thrown away like an int.
     */
    struct Entry
    {
        /** Base name, no directory and no extension. */
        char               name[MAX_CONFIG_NAME];

        /** Size on disk. */
        unsigned long long bytes;

        /** Local time, as "2026-08-09 14:32", ready to draw. */
        char               modified[24];
    };

    /**
     * What one config file contains, as Describe counts it.
     *
     * These are counts of what is written in the FILE, not of what the running
     * build could do with it. A config saved by a build that had one control
     * more still reports that control among its settings, because the question
     * a config manager is answering is how big this file is, not how much of
     * it would survive a load.
     *
     * A colour counts as the one setting it is, not as the several lines it
     * spans, and `loaded` counts a subset of `scripts` so it is never larger.
     */
    struct Summary
    {
        int settings;   /* control assignments in the settings section */
        int hotkeys;    /* well-formed binds in the keybinds section   */
        int scripts;    /* entries in the scripts section              */
        int loaded;     /* of those scripts, how many say loaded       */
    };

    /**
     * Writes <name>.cfg: the settings reachable through Categories(), then the
     * keybinds, then the script states. Walks the definition tables in defs.h,
     * so a control persists the moment it is declared there and never needs a
     * second entry anywhere.
     *
     * The write goes to a temporary file that is moved over the real one only
     * once it is complete, so an interrupted save leaves the previous config
     * intact rather than a truncated one.
     *
     * `const char* name` is a C string: a pointer to the first character of a
     * run of bytes that ends at a zero byte. It is not a String object, it
     * carries no length and it owns nothing, so the caller has to keep the
     * characters alive for the duration of the call.
     *
     * @param name  base name only, with no directory and no ".cfg" suffix.
     *              Refused outright if it is empty, too long, or holds
     *              anything that could point outside the config directory.
     * @return      false if the name was refused, the temporary file could not
     *              be opened or written, or it could not be moved into place.
     *              In every one of those cases the previous config is exactly
     *              as it was.
     */
    bool Save(const char* name);

    /**
     * Called with true just before a config is written or read and with false
     * just after, so a host can put state that a control shows but the config
     * must not hold (a per-map override) aside for the duration.
     */
    inline void (*aroundFileIo)(bool before) = nullptr;

    /**
     * Reads <name>.cfg back into the live Settings. Best-effort within the
     * file: a line the parser does not recognise is skipped rather than
     * reported, and only the file as a whole is reported on.
     *
     * Replaces the bind set rather than merging into it, so a control the file
     * does not mention comes back unbound. Nothing is touched at all unless
     * the file opens, so a NotFound or an Unreadable leaves the current
     * settings and binds alone.
     *
     * @return  Ok when the file was read, NotFound when there is no such
     *          config, Unreadable when the file exists but would not open
     */
    LoadResult Load(const char* name);

    /**
     * Counts what is in <name>.cfg. Reads the file and changes nothing.
     *
     * Nothing at all: not the live Settings, not the bind set, not the script
     * states, and not the file. That is the entire reason this exists next to
     * Load rather than being folded into it. Loading a config to find out what
     * is in it would replace the settings the user is looking at while they
     * are still deciding whether they want it, and there is no way back from
     * that, so a config the user has merely selected is described this way
     * instead.
     *
     * It is the same parser Load uses, counting where Load assigns, so a line
     * Load would reject for its shape is a line this does not count either.
     *
     * Shape, not ownership: a settings line naming a control this build does
     * not have is still counted, because the question being answered is how
     * much this FILE holds and not how much of it this build would keep. A
     * keybind line is checked further, against the same bind grammar and the
     * same key-name test Load applies, since a key name means the same thing in
     * every build. So the settings figure can exceed what a load would apply,
     * and the keybind figure cannot.
     *
     * `Summary& out` is a reference: the caller's own struct rather than a
     * copy of it, so the assignments inside write straight into theirs. It is
     * how a function hands back a second result alongside its bool, and the
     * reason nothing is returned by value here.
     *
     * @param name  base name only, exactly as Load takes it
     * @param out   written only on success, and left completely untouched
     *              otherwise, so a caller may keep whatever it had on a false
     * @return      false when the name was refused, there is no such config,
     *              or the file would not open
     */
    bool Describe(const char* name, Summary& out);

    /**
     * Every "<something>.cfg" beside the host executable, newest first.
     *
     * @param out       the caller's own array, filled from the front. Nothing
     *                  is allocated here and the caller keeps ownership.
     * @param maxCount  how many entries `out` has room for. Once that many are
     *                  held, an older config is dropped rather than written
     *                  past the end, so what comes back is always the newest
     *                  maxCount configs.
     * @return          how many entries were written, 0 through maxCount
     */
    int List(Entry* out, int maxCount);

    /**
     * Whether a config of that name is on disk. False for a name Save would
     * refuse, since no such config can exist.
     */
    bool Exists(const char* name);

    /**
     * Writes `name`'s file from text kept in pieces (the shipped default config), when it doesn't exist yet. Never
     * overwrites. False when it exists already or the write failed.
     */
    bool Install(const char* name, const char* const* pieces, size_t count);

    /**
     * Deletes one config, refusing exactly the names Save refuses.
     *
     * Only the file is touched. Which config the menu currently considers
     * active is not something this file knows, so deleting the active one is
     * allowed and the caller is the one that has to decide what the Panel
     * should show afterwards.
     *
     * @return  false when the name was refused or the file could not be
     *          deleted, including when it was not there to begin with
     */
    bool Remove(const char* name);
}
