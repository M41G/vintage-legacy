// Finding the 2018 client, remembering paths, launching it, and spotting it when it already runs.
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::Mutex;
use std::time::{Duration, Instant};

use crate::BUILD;

#[derive(Clone)]
pub struct Settings {
    pub game: PathBuf,
    pub dll: PathBuf,
    pub width: u32,
    pub height: u32,
}

fn exe_dir() -> PathBuf {
    std::env::current_exe().ok().and_then(|p| p.parent().map(Path::to_path_buf)).unwrap_or_default()
}

fn settings_file() -> PathBuf {
    exe_dir().join("launcher.ini")
}

impl Settings {
    // launcher.ini next to the exe, then whatever the search turns up
    pub fn load() -> Self {
        // the primary monitor's size by default: the game runs borderless over it
        use windows_sys::Win32::UI::WindowsAndMessaging::{GetSystemMetrics, SM_CXSCREEN, SM_CYSCREEN};
        let (width, height) = unsafe { (GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)) };
        let mut settings = Settings { game: PathBuf::new(), dll: PathBuf::new(),
            width: if width > 0 { width as u32 } else { 1920 }, height: if height > 0 { height as u32 } else { 1080 } };
        if let Ok(text) = std::fs::read_to_string(settings_file()) {
            for line in text.lines() {
                match line.split_once('=') {
                    Some(("game", v)) => settings.game = PathBuf::from(v.trim()),
                    Some(("dll", v)) => settings.dll = PathBuf::from(v.trim()),
                    Some(("width", v)) => settings.width = v.trim().parse().unwrap_or(settings.width),
                    Some(("height", v)) => settings.height = v.trim().parse().unwrap_or(settings.height),
                    _ => {}
                }
            }
        }
        if !is_legacy(&settings.game) {
            if let Some(found) = find_game() {
                settings.game = found;
            }
        }
        if !settings.dll.is_file() {
            if let Some(found) = find_dll() {
                settings.dll = found;
            }
        }
        settings
    }

    pub fn save(&self) {
        let text = format!("game={}\ndll={}\nwidth={}\nheight={}\n", self.game.display(), self.dll.display(), self.width, self.height);
        let _ = std::fs::write(settings_file(), text);
    }
}

// csgo.exe whose csgo\steam.inf says patch 1.36.2.9
pub fn is_legacy(exe: &Path) -> bool {
    if !exe.is_file() {
        return false;
    }
    let Some(dir) = exe.parent() else { return false };
    std::fs::read_to_string(dir.join("csgo").join("steam.inf"))
        .map(|inf| inf.lines().any(|line| line.trim() == format!("PatchVersion={BUILD}")))
        .unwrap_or(false)
}

// the usual places a 2018 copy lives: the Legacy folder, every Steam library, common drive spots
fn find_game() -> Option<PathBuf> {
    let mut candidates = Vec::new();
    if let Ok(profile) = std::env::var("USERPROFILE") {
        candidates.push(PathBuf::from(&profile).join(r"Documents\My Games\Legacy\csgo.exe"));
        candidates.push(PathBuf::from(&profile).join(r"Desktop\Legacy\csgo.exe"));
    }
    for library in steam_libraries() {
        candidates.push(library.join(r"steamapps\common\Counter-Strike Global Offensive\csgo.exe"));
    }
    for drive in 'C'..='Z' {
        for spot in [r"Games\Legacy\csgo.exe", r"Games\csgo_legacy\csgo.exe", r"csgo_legacy\csgo.exe", r"Legacy\csgo.exe",
            r"SteamLibrary\steamapps\common\Counter-Strike Global Offensive\csgo.exe"] {
            candidates.push(PathBuf::from(format!("{drive}:\\{spot}")));
        }
    }
    candidates.into_iter().find(|path| is_legacy(path))
}

// Steam's install path from the registry, plus every "path" in its libraryfolders.vdf
fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(Some(0)).collect()
}

// a text value under HKCU\Software\Valve\Steam, where Steam keeps its install path and exe
fn steam_string(name: &str) -> Option<String> {
    use windows_sys::Win32::System::Registry::{HKEY_CURRENT_USER, RRF_RT_REG_SZ, RegGetValueW};
    let mut buffer = vec![0u16; 1024];
    let mut size = (buffer.len() * 2) as u32;
    let found = unsafe {
        RegGetValueW(HKEY_CURRENT_USER, wide(r"Software\Valve\Steam").as_ptr(), wide(name).as_ptr(), RRF_RT_REG_SZ,
            std::ptr::null_mut(), buffer.as_mut_ptr().cast(), &mut size)
    } == 0;
    found.then(|| String::from_utf16_lossy(&buffer[..(size as usize / 2).saturating_sub(1)]))
}

fn steam_libraries() -> Vec<PathBuf> {
    let Some(steam) = steam_string("SteamPath") else { return Vec::new() };
    let steam = PathBuf::from(steam);
    let mut libraries = vec![steam.clone()];
    if let Ok(vdf) = std::fs::read_to_string(steam.join(r"steamapps\libraryfolders.vdf")) {
        for line in vdf.lines() {
            let parts: Vec<&str> = line.split('"').collect();
            if parts.len() >= 4 && parts[1] == "path" {
                libraries.push(PathBuf::from(parts[3].replace(r"\\", r"\")));
            }
        }
    }
    libraries
}

// Vintage.dll next to the launcher, else the repo's build output above it
fn find_dll() -> Option<PathBuf> {
    let beside = exe_dir().join("Vintage.dll");
    if beside.is_file() {
        return Some(beside);
    }
    let mut dir = exe_dir();
    for _ in 0..6 {
        let built = dir.join(r"CSGO SDK\stable\Vintage.dll");
        if built.is_file() {
            return Some(built);
        }
        dir = dir.parent()?.to_path_buf();
    }
    None
}

// the game as play.ps1 starts it: borderless (exclusive fullscreen crashes this client), -insecure
// The child is kept, not just its pid: while its handle is open Windows can't hand the pid to another process
pub fn launch(settings: &Settings) -> Result<std::process::Child, String> {
    let dir = settings.game.parent().ok_or("Bad game path.")?;
    let child = Command::new(&settings.game)
        .current_dir(dir)
        .args(["-steam", "-insecure", "-windowed", "-noborder", "-novid", "-console", "-condebug", "-w", &settings.width.to_string(),
            "-h", &settings.height.to_string()])
        .spawn()
        .map_err(|e| format!("Couldn't start the game: {e}"))?;
    Ok(child)
}

// Steam is up and signed in: its process is running and it has set the signed-in account
fn steam_ready() -> bool {
    use windows_sys::Win32::System::Registry::{HKEY_CURRENT_USER, RRF_RT_REG_DWORD, RegGetValueW};
    let mut user = 0u32;
    let mut size = 4u32;
    let signed_in = unsafe {
        RegGetValueW(HKEY_CURRENT_USER, wide(r"Software\Valve\Steam\ActiveProcess").as_ptr(), wide("ActiveUser").as_ptr(),
            RRF_RT_REG_DWORD, std::ptr::null_mut(), (&mut user as *mut u32).cast(), &mut size)
    } == 0 && user != 0;
    // ActiveUser can be left set after a crash, so the process must be there too
    signed_in && process_running("steam.exe")
}

fn process_running(name: &str) -> bool {
    let Ok(mut system) = sysinfo::System::new() else { return false };
    system.refresh_processes_specifics(sysinfo::ProcessesToUpdate::All, true, sysinfo::ProcessRefreshKind::nothing());
    system.processes().values().any(|p| p.name().eq_ignore_ascii_case(name))
}

// the game quits at once without a signed-in Steam: start Steam when it isn't running and wait for it
pub fn ensure_steam(report: impl Fn(&str)) -> Result<(), String> {
    if steam_ready() {
        return Ok(());
    }
    if !process_running("steam.exe") {
        let exe = steam_string("SteamExe").ok_or("Steam isn't installed, or its path isn't in the registry.")?;
        report("Starting Steam...");
        Command::new(&exe).arg("-silent").spawn().map_err(|e| format!("Couldn't start Steam: {e}"))?;
    }
    report("Waiting for Steam to sign in...");
    let started = Instant::now();
    while !steam_ready() {
        if started.elapsed() > Duration::from_secs(120) {
            return Err("Steam didn't sign in within 2 minutes. Sign in, then press Launch again.".into());
        }
        std::thread::sleep(Duration::from_millis(500));
    }
    // signed in comes a moment before Steam answers games; give it time to settle
    std::thread::sleep(Duration::from_secs(3));
    Ok(())
}

pub fn wait_for_window(pid: u32) -> Result<(), String> {
    let started = Instant::now();
    loop {
        if window_of(pid) {
            return Ok(());
        }
        if !alive(pid) {
            return Err("The game closed before its window opened. Is Steam running?".into());
        }
        if started.elapsed() > Duration::from_secs(120) {
            return Err("The game window never appeared.".into());
        }
        std::thread::sleep(Duration::from_millis(250));
    }
}

fn window_of(pid: u32) -> bool {
    use windows_sys::Win32::Foundation::{HWND, LPARAM};
    use windows_sys::Win32::UI::WindowsAndMessaging::{EnumWindows, GetWindowThreadProcessId, IsWindowVisible};
    struct Search { pid: u32, found: bool }
    unsafe extern "system" fn each(hwnd: HWND, lparam: LPARAM) -> i32 {
        let search = unsafe { &mut *(lparam as *mut Search) };
        let mut owner = 0u32;
        unsafe { GetWindowThreadProcessId(hwnd, &mut owner) };
        if owner == search.pid && unsafe { IsWindowVisible(hwnd) } != 0 {
            search.found = true;
            return 0;
        }
        1
    }
    let mut search = Search { pid, found: false };
    unsafe { EnumWindows(Some(each), &mut search as *mut Search as LPARAM) };
    search.found
}

pub fn alive(pid: u32) -> bool {
    let Ok(mut system) = sysinfo::System::new() else { return true };
    system.refresh_processes(sysinfo::ProcessesToUpdate::Some(&[sysinfo::Pid::from_u32(pid)]), true);
    system.process(sysinfo::Pid::from_u32(pid)).is_some()
}

#[derive(Clone)]
pub struct Running {
    pub pid: u32,
    pub insecure: bool,
    pub legacy: bool,
}

pub fn running() -> Option<Running> {
    let mut system = sysinfo::System::new().ok()?;
    system.refresh_processes_specifics(sysinfo::ProcessesToUpdate::All, true,
        sysinfo::ProcessRefreshKind::nothing().with_cmd(sysinfo::UpdateKind::Always).with_exe(sysinfo::UpdateKind::Always));
    // with several csgo.exe running, the 2018 one is the one that matters
    let games: Vec<_> = system.processes().values().filter(|p| p.name().eq_ignore_ascii_case("csgo.exe")).collect();
    games.iter().copied().find(|p| p.exe().is_some_and(is_legacy)).or(games.first().copied()).map(|p| Running {
        pid: p.pid().as_u32(),
        insecure: p.cmd().iter().any(|arg| arg.to_string_lossy().eq_ignore_ascii_case("-insecure")),
        legacy: p.exe().is_some_and(is_legacy),
    })
}

// the process list is slow to read: a background thread refreshes it every 2 s for the button label, so the
// window doesn't stall while it reads every process's command line
pub fn running_cached(ctx: &eframe::egui::Context) -> Option<Running> {
    static CACHE: Mutex<Option<Running>> = Mutex::new(None);
    static STARTED: std::sync::Once = std::sync::Once::new();
    let ctx = ctx.clone();
    STARTED.call_once(move || {
        std::thread::spawn(move || loop {
            let found = running();
            *CACHE.lock().unwrap() = found;
            ctx.request_repaint();
            std::thread::sleep(Duration::from_secs(2));
        });
    });
    CACHE.lock().unwrap().clone()
}
