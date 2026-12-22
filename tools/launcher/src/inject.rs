// A plain LoadLibraryW injection: write the DLL path into the game, start a thread at LoadLibraryW.
// The launcher is built 32-bit, so its own kernel32!LoadLibraryW is the address the 32-bit game uses
// (system DLLs load at the same base in every process for the session).
use std::path::Path;

use windows_sys::Win32::Foundation::{CloseHandle, ERROR_BAD_LENGTH, GetLastError, INVALID_HANDLE_VALUE, WAIT_OBJECT_0};
use windows_sys::Win32::System::Diagnostics::Debug::WriteProcessMemory;
use windows_sys::Win32::System::Diagnostics::ToolHelp::{
    CreateToolhelp32Snapshot, MODULEENTRY32W, Module32FirstW, Module32NextW, TH32CS_SNAPMODULE, TH32CS_SNAPMODULE32,
};
use windows_sys::Win32::System::LibraryLoader::{GetModuleHandleA, GetProcAddress};
use windows_sys::Win32::System::Memory::{MEM_COMMIT, MEM_RELEASE, MEM_RESERVE, PAGE_READWRITE, VirtualAllocEx, VirtualFreeEx};
use windows_sys::Win32::System::Threading::{
    CreateRemoteThread, GetExitCodeThread, OpenProcess, PROCESS_CREATE_THREAD, PROCESS_QUERY_INFORMATION, PROCESS_VM_OPERATION,
    PROCESS_VM_READ, PROCESS_VM_WRITE, WaitForSingleObject,
};

// Whether the game already has Vintage loaded: as Vintage.dll, as the picked file (Browse takes any name), or as any
// .dll.live copy, which only the launcher makes. A second copy would hook everything twice and crash the game.
fn already_loaded(pid: u32, dll: &Path) -> Result<bool, String> {
    let picked = dll.file_name().unwrap_or_default().to_string_lossy().to_ascii_lowercase();
    has_module(pid, |name| name == "vintage.dll" || name == picked || name.ends_with(".dll.live"))
}

// Waits for a module the game loads late in its start: injecting before the client has built its HUD fails Vintage's
// setup (the DLL then shows why and unloads itself, so a retry works)
pub fn wait_for_module(pid: u32, name: &str, timeout: std::time::Duration) -> Result<(), String> {
    let start = std::time::Instant::now();
    // a failed module list counts as not loaded yet: a starting process can refuse one
    while !has_module(pid, |module| module == name).unwrap_or(false) {
        if !crate::game::alive(pid) {
            return Err("The game closed before it finished starting.".to_owned());
        }
        if start.elapsed() > timeout {
            return Err(format!("The game didn't finish starting ({name} never loaded)."));
        }
        std::thread::sleep(std::time::Duration::from_millis(250));
    }
    Ok(())
}

// An error, not false, when the module list can't be read: "not loaded" then let Vintage be injected twice
fn has_module(pid: u32, matches: impl Fn(&str) -> bool) -> Result<bool, String> {
    unsafe {
        let mut snapshot = INVALID_HANDLE_VALUE;
        let mut error = 0;
        // ERROR_BAD_LENGTH: the list changed while it was read (a module loading), so it is worth another try
        for _ in 0..5 {
            snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
            if snapshot != INVALID_HANDLE_VALUE {
                break;
            }
            error = GetLastError();
            if error != ERROR_BAD_LENGTH {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(50));
        }
        if snapshot == INVALID_HANDLE_VALUE {
            return Err(format!("Couldn't list the game's modules (error {error}). Try again."));
        }
        let mut entry: MODULEENTRY32W = std::mem::zeroed();
        entry.dwSize = std::mem::size_of::<MODULEENTRY32W>() as u32;
        let mut found = false;
        let mut more = Module32FirstW(snapshot, &mut entry) != 0;
        while more && !found {
            let length = entry.szModule.iter().position(|&c| c == 0).unwrap_or(entry.szModule.len());
            let name = String::from_utf16_lossy(&entry.szModule[..length]).to_ascii_lowercase();
            found = matches(&name);
            more = Module32NextW(snapshot, &mut entry) != 0;
        }
        CloseHandle(snapshot);
        Ok(found)
    }
}

pub fn inject(pid: u32, dll: &Path) -> Result<(), String> {
    let dll = std::fs::canonicalize(dll).map_err(|e| format!("Vintage.dll: {e}"))?;
    if already_loaded(pid, &dll)? {
        return Err("Vintage is already loaded in this game.".into());
    }
    // keep the map that matches the DLL being injected, to read log.crash offsets after later rebuilds
    let map = dll.with_extension("map");
    if map.is_file() {
        let _ = std::fs::copy(&map, dll.with_extension("map.live"));
    }
    // the game locks the file it loads: it gets a copy, so a rebuild can replace Vintage.dll while it runs
    let live = dll.with_extension("dll.live");
    let dll = if std::fs::copy(&dll, &live).is_ok() { live } else { dll };
    // canonicalize gives a \\?\ path; LoadLibraryW takes it, but a plain one reads better in crash logs
    let text = dll.display().to_string();
    // \\?\UNC\server\share is \\server\share: trimming only \\?\ left a relative UNC\... path
    let plain = match text.strip_prefix(r"\\?\UNC\") {
        Some(rest) => format!(r"\\{rest}"),
        None => text.trim_start_matches(r"\\?\").to_owned(),
    };
    let path: Vec<u16> = plain.encode_utf16().chain(Some(0)).collect();
    let bytes = path.len() * 2;

    unsafe {
        let process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ, 0, pid);
        if process.is_null() {
            return Err("Couldn't open the game process (run the launcher as the same user as the game).".into());
        }
        let result = (|| {
            let remote = VirtualAllocEx(process, std::ptr::null(), bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if remote.is_null() {
                return Err("Couldn't allocate memory in the game.".to_owned());
            }
            let mut still_loading = false;
            let outcome = (|| {
                if WriteProcessMemory(process, remote, path.as_ptr().cast(), bytes, std::ptr::null_mut()) == 0 {
                    return Err("Couldn't write the DLL path into the game.".to_owned());
                }
                let kernel32 = GetModuleHandleA(c"kernel32.dll".as_ptr().cast());
                let load_library = GetProcAddress(kernel32, c"LoadLibraryW".as_ptr().cast()).ok_or("LoadLibraryW not found.")?;
                let thread = CreateRemoteThread(process, std::ptr::null(), 0, Some(std::mem::transmute(load_library)), remote, 0, std::ptr::null_mut());
                if thread.is_null() {
                    return Err("Couldn't start the loading thread in the game.".to_owned());
                }
                let waited = WaitForSingleObject(thread, 15_000);
                let mut module = 0u32;
                GetExitCodeThread(thread, &mut module);
                CloseHandle(thread);
                if waited != WAIT_OBJECT_0 {
                    still_loading = true;
                    return Err("The game didn't finish loading Vintage in 15 s.".to_owned());
                }
                // the thread's exit code is LoadLibraryW's return: the module base, 0 when it failed
                if module == 0 {
                    return Err("The game refused Vintage.dll (LoadLibrary failed). Is it the 32-bit build?".to_owned());
                }
                Ok(())
            })();
            // still running: LoadLibraryW may not have read the path yet, so the few bytes stay allocated
            if !still_loading {
                VirtualFreeEx(process, remote, 0, MEM_RELEASE);
            }
            outcome
        })();
        CloseHandle(process);
        result
    }
}
