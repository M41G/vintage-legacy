// The launcher carries two files it can install for Vintage, when they are in bundle/ at build time (bundle/ is
// not in the repo: the font's licence is personal use only, the DLL is Microsoft's):
//   bundle/smallest_pixel-7.ttf  the ESP font, copied into the game's vintage_fonts\
//   bundle/d3dx9_43.dll          the DirectX 9 helper Vintage links, from the D3DX9 NuGet package (scripts/get-d3dx.ps1)
fn main() {
    println!("cargo::rustc-check-cfg=cfg(bundled_font)");
    println!("cargo::rustc-check-cfg=cfg(bundled_d3dx)");
    for (file, flag) in [("bundle/smallest_pixel-7.ttf", "bundled_font"), ("bundle/d3dx9_43.dll", "bundled_d3dx")] {
        println!("cargo::rerun-if-changed={file}");
        if std::path::Path::new(file).is_file() {
            println!("cargo::rustc-cfg={flag}");
        }
    }
    // the exe's icon: icon.ico (drawn from assets/vintage-icon.svg) compiled by the Windows SDK's rc.exe: rc /fo icon.res icon.rc
    println!("cargo::rerun-if-changed=icon.res");
    println!("cargo::rustc-link-arg-bins={}/icon.res", std::env::var("CARGO_MANIFEST_DIR").unwrap());
}
