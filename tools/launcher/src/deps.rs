// What Vintage needs besides itself: the ESP pixel font in the game's vintage_fonts\ folder, and d3dx9_43.dll
// (the DirectX 9 June 2010 helper) where the 32-bit game can load it. Both are copied from the launcher itself.
use std::path::{Path, PathBuf};

const FONT_FILE: &str = "smallest_pixel-7.ttf";
#[cfg(bundled_font)]
const FONT: Option<&[u8]> = Some(include_bytes!("../bundle/smallest_pixel-7.ttf"));
#[cfg(not(bundled_font))]
const FONT: Option<&[u8]> = None;
#[cfg(bundled_d3dx)]
const D3DX: Option<&[u8]> = Some(include_bytes!("../bundle/d3dx9_43.dll"));
#[cfg(not(bundled_d3dx))]
const D3DX: Option<&[u8]> = None;

fn font_path(game_dir: &Path) -> PathBuf {
    game_dir.join("vintage_fonts").join(FONT_FILE)
}

// a 32-bit process looks in its own folder, then SysWOW64 (on 64-bit Windows; System32 on 32-bit)
fn d3dx_present(game_dir: &Path) -> bool {
    let windows = std::env::var_os("SystemRoot").map(PathBuf::from).unwrap_or_else(|| PathBuf::from(r"C:\Windows"));
    [game_dir.join("d3dx9_43.dll"), windows.join("SysWOW64").join("d3dx9_43.dll"), windows.join("System32").join("d3dx9_43.dll")]
        .iter()
        .any(|p| p.is_file())
}

pub struct Status {
    pub font: bool,
    pub d3dx: bool,
}

impl Status {
    // d3dx is required (Vintage won't load without it); the font is optional, the ESP falls back without it
    pub fn ok(&self) -> bool {
        self.d3dx && (self.font || FONT.is_none())
    }
}

pub fn check(game_exe: &Path) -> Status {
    let Some(dir) = game_exe.parent() else { return Status { font: false, d3dx: false } };
    Status { font: font_path(dir).is_file(), d3dx: d3dx_present(dir) }
}

// copies whatever is missing; the text says what it did
pub fn install(game_exe: &Path) -> Result<String, String> {
    let dir = game_exe.parent().ok_or("Pick the game's csgo.exe first.")?;
    let mut done = Vec::new();
    // a launcher built without the font skips it; the d3dx step below still runs
    if let (false, Some(bytes)) = (font_path(dir).is_file(), FONT) {
        std::fs::create_dir_all(dir.join("vintage_fonts")).map_err(|e| format!("Couldn't create vintage_fonts: {e}"))?;
        std::fs::write(font_path(dir), bytes).map_err(|e| format!("Couldn't write the font: {e}"))?;
        done.push("ESP font");
    }
    if !d3dx_present(dir) {
        let bytes = D3DX.ok_or("d3dx9_43.dll is missing and this launcher was built without it.")?;
        std::fs::write(dir.join("d3dx9_43.dll"), bytes).map_err(|e| format!("Couldn't write d3dx9_43.dll: {e}"))?;
        done.push("d3dx9_43.dll");
    }
    Ok(if done.is_empty() { "Everything was already installed.".to_owned() } else { format!("Installed: {}.", done.join(", ")) })
}
