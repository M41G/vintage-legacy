// A plain LoadLibraryW injection: write the DLL path into the game, start a thread at LoadLibraryW.
// The launcher is built 32-bit, so its own kernel32!LoadLibraryW is the address the 32-bit game uses
// (system DLLs load at the same base in every process for the session).
use std::path::Path;

use windows_sys::Win32::Foundation::{CloseHandle, WAIT_OBJECT_0};
use windows_sys::Win32::System::Diagnostics::Debug::WriteProcessMemory;
use windows_sys::Win32::System::LibraryLoader::{GetModuleHandleA, GetProcAddress};
use windows_sys::Win32::System::Memory::{MEM_COMMIT, MEM_RELEASE, MEM_RESERVE, PAGE_READWRITE, VirtualAllocEx, VirtualFreeEx};
use windows_sys::Win32::System::Threading::{
    CreateRemoteThread, GetExitCodeThread, OpenProcess, PROCESS_CREATE_THREAD, PROCESS_QUERY_INFORMATION, PROCESS_VM_OPERATION,
    PROCESS_VM_READ, PROCESS_VM_WRITE, WaitForSingleObject,
};

pub fn inject(pid: u32, dll: &Path) -> Result<(), String> {
    let dll = std::fs::canonicalize(dll).map_err(|e| format!("Vintage.dll: {e}"))?;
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
    let path: Vec<u16> = text.trim_start_matches(r"\\?\").encode_utf16().chain(Some(0)).collect();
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
