# Builds site/menu from the menu's own sources; run through scripts/build-web-menu.ps1, which finds Emscripten.
#   python web/tools/build.py [--assets <folder>] [--out <folder>] [--debug]
# The sources are compiled as they are. Where the web needs another file, clang's overlay shows it the one at the same
# path under web/replace; the few lines that can't stay as they are, are changed in a copy (PATCHES). It all runs in the
# sources' folder with short paths: the overlay doesn't know "C:/x/Vintage\\../SDK" for the file it is.
import argparse, concurrent.futures, glob, json, os, subprocess, sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))).replace('\\', '/')
CHEAT, WEB = REPO + '/CSGO SDK', REPO + '/web'
arguments = argparse.ArgumentParser()
arguments.add_argument('--assets', default=WEB + '/assets')
arguments.add_argument('--out', default=REPO + '/site/menu')
arguments.add_argument('--debug', action='store_true')
options = arguments.parse_args()
work = WEB + ('/build-debug' if options.debug else '/build')
os.makedirs(work, exist_ok=True)
os.makedirs(options.out, exist_ok=True)

PATCHES = {
    # an empty __VA_ARGS__ leaves a comma only MSVC forgives; its options reach into std::any where MSVC keeps the value
    'SDK/CVariables.hpp': [('XorStr(#name), __VA_ARGS__ )', 'XorStr(#name), ##__VA_ARGS__ )'),
                           ('reinterpret_cast<T*>(pair', 'std::any_cast<T>(pair'), ('reinterpret_cast<KeyBind_t*>(pair', 'std::any_cast<KeyBind_t>(pair')],
    # our character holds its rifle: the picture is wide enough for it seen from the side
    'Vintage/preview.cpp': [('int(tall * ASPECT) + margin * 2', 'int(tall * ASPECT * 1.65f) + margin * 2')],
    # (i) texts end inside the part of the canvas the page shows
    'Vintage/menu/menu.cpp': [('screen = ImGui::GetIO().DisplaySize;\n                        ImVec2 boxMin',
                               'screen(ImGui::GetIO().DisplaySize.x - Scaled(10.0f), ImGui::GetIO().DisplaySize.y - Scaled(10.0f));\n                        ImVec2 boxMin')],
    # finishes are drawn faster, and the editor's tiles stay empty until theirs is
    'Vintage/skins.cpp': [('const Picture& shown = entry.picture.texture ? entry.picture : plain;',
                           'static const Picture none; const Picture& shown = entry.picture.texture ? entry.picture : job >= KIT_JOBS ? none : plain;'),
                          ('tileModel->Update(ReadGameFile, view, WIDTH, HEIGHT);',
                           'const ULONGLONG until = GetTickCount64() + 8; do tileModel->Update(ReadGameFile, view, WIDTH, HEIGHT); while (!tileModel->Ready() && !tileModel->Failed() && GetTickCount64() < until);')],
    # our finishes wear off in scratches: the game's paint maps, which the real preview reads that from, aren't here
    'Vintage/vtf_image.cpp': [
        ('namespace weaponview {\n', '#include "' + WEB + '/wear.hpp"\nnamespace weaponview {\n'),
        ('mask_paint * (1.0f - wear * 0.40f)', 'mask_paint * paint_left(u, v, wear, seed)'),
        ('const float dirt =', 'for (float& c : col) c += (0.30f - c) * (1.0f - paint_left(u, v, wear, seed)) * 0.6f;\n                const float dirt =')],
}


def write(path, text):
    """Only when it changed, so what depends on it isn't built again."""
    if not os.path.exists(path) or open(path, encoding='utf-8').read() != text:
        open(path, 'w', encoding='utf-8', newline='').write(text)


replaced = {os.path.relpath(path, WEB + '/replace').replace('\\', '/'): path.replace('\\', '/')
            for path in glob.glob(WEB + '/replace/**/*.hpp', recursive=True)}
for name, changes in PATCHES.items():
    text = open(f'{CHEAT}/{name}', encoding='utf-8').read()
    for old, new in changes:
        assert old in text, f'{name} changed: "{old}" is gone, see PATCHES'
        text = text.replace(old, new, 1 if old.startswith('namespace') else -1)
    replaced[name] = f'{work}/{os.path.basename(name)}'
    write(replaced[name], text)
replaced['Renderer/Textures/weaponicons.h'] = work + '/weaponicons.h'  # the cheat's copies the game's own icons: see icons.py
write(work + '/weaponicons.h', f"#pragma once\ninline char weaponicons[] = {{ {', '.join(map(str, open(WEB + '/fonts/vintage-icons.ttf', 'rb').read()))} }};\n")
write(work + '/.gitignore', '*\n')
write(work + '/overlay.json', json.dumps({'version': 0, 'case-sensitive': 'false', 'roots': [
    {'name': f'{CHEAT}/{name}', 'type': 'file', 'external-contents': path} for name, path in replaced.items()]}, indent=1))

SOURCES = [f'{CHEAT}/Vintage/{name}.cpp' for name in ('defs', 'preview', 'skins', 'playerlist', 'nades', 'player_model', 'weapon_model', 'studio_model', 'vtf_image')]
SOURCES += glob.glob(CHEAT + '/Vintage/menu/**/*.cpp', recursive=True) + glob.glob(CHEAT + '/Vintage/imgui/*.cpp') + glob.glob(WEB + '/*.cpp')
SPEED = ['-O0', '-g'] if options.debug else ['-O3', '-msimd128', '-DNDEBUG']
FLAGS = [*SPEED, '-std=c++20', '-fms-extensions', '-w', '-fno-access-control', '-DVINTAGE_WEB', '-DIMGUI_DISABLE_DEMO_WINDOWS', '-DIMGUI_DISABLE_DEBUG_TOOLS',
         '-include', 'windows.h', '-ivfsoverlay', work + '/overlay.json', '-I../web/include', '-IVintage/menu', '-IVintage/imgui', '-I.',
         f'-ffile-prefix-map={REPO}=.']
COMPILER = os.environ['VINTAGE_EMXX']


def run(command):
    done = subprocess.run(command, cwd=CHEAT, capture_output=True, text=True, encoding='utf-8', errors='replace')
    if done.returncode or done.stderr.strip():
        print(done.stderr[-6000:], file=sys.stderr)
    return done.returncode == 0


def compile_one(source):
    source = source.replace('\\', '/')
    target = f'{work}/{os.path.relpath(source, REPO)}'.replace('\\', '/').replace('CSGO SDK/', '') + '.o'
    os.makedirs(os.path.dirname(target), exist_ok=True)
    listed = target[:-2] + '.d'
    if os.path.exists(target) and os.path.exists(listed):
        built = os.path.getmtime(target)
        needs = open(listed, encoding='utf-8').read().replace('\\\n', ' ').replace('\\ ', '\0').split()[1:]
        if all(os.path.exists(path := os.path.join(CHEAT, need.replace('\0', ' '))) and os.path.getmtime(path) <= built for need in [*needs, *extra]):
            return target
    print('compiling', os.path.basename(source), flush=True)
    own = ['-Dparse_studio_model=parse_valve_studio_model'] if source.endswith('/studio_model.cpp') else []  # game.cpp reads ours
    return target if run([COMPILER, '-c', os.path.relpath(source, CHEAT).replace('\\', '/'), '-o', target, '-MMD', '-MF', listed, *FLAGS, *own]) else None


extra = [work + '/overlay.json', os.path.abspath(__file__), *replaced.values()]
with concurrent.futures.ThreadPoolExecutor(max(1, (os.cpu_count() or 4) // 2)) as pool:
    objects = list(pool.map(compile_one, SOURCES))
if None in objects:
    sys.exit('a file did not compile')

fonts = {'vintage-ui': 'segoeui', 'vintage-ui-bold': 'segoeuib', 'vintage-hud': 'calibri', 'vintage-hud-bold': 'calibrib'}
print('linking', flush=True)
if not run([COMPILER, *objects, *SPEED, '-o', options.out + '/vintage-menu.js', '--pre-js', WEB + '/menu.js', '-Wl,--wrap=fopen',
            '-sMODULARIZE', '-sEXPORT_NAME=VintageMenu', '-sENVIRONMENT=web', '-sMIN_WEBGL_VERSION=2', '-sMAX_WEBGL_VERSION=2', '-sALLOW_MEMORY_GROWTH',
            '-sINITIAL_MEMORY=64MB', '-sSTACK_SIZE=1MB', '-sFORCE_FILESYSTEM', '-sEXPORTED_RUNTIME_METHODS=ccall',
            '-sDEFAULT_LIBRARY_FUNCS_TO_INCLUDE=$specialHTMLTargets',
            *[part for ours, real in fonts.items() for part in ('--embed-file', f'{WEB}/fonts/{ours}.ttf@/app/Fonts/{real}.ttf')],
            '--embed-file', WEB + '/fonts/vintage-pixel.ttf@/app/vintage_fonts/smallest_pixel-7.ttf']):
    sys.exit('it did not link')
subprocess.run([sys.executable, WEB + '/tools/pack.py', options.assets, options.out + '/vintage-menu.pak'], check=True)
for name in ('vintage-menu.js', 'vintage-menu.wasm', 'vintage-menu.pak'):
    print(f'{name}: {os.path.getsize(f"{options.out}/{name}") / 1024:.0f} KB')
