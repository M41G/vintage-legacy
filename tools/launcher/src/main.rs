// Vintage launcher: finds the 2018 client (build 1.36.2.9), starts it with -insecure and injects
// Vintage.dll with a plain LoadLibrary call, or injects into an already running -insecure game.
// The same steps as scripts/play.ps1, in a window. No downloads, no updates, no stealth.
#![windows_subsystem = "windows"]

mod deps;
mod game;
mod inject;

use eframe::egui::{self, Color32, CornerRadius, FontFamily, FontId, Pos2, Rect, RichText, Sense, Shape, Stroke, StrokeKind, Vec2};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

const BUILD: &str = "1.36.2.9";

// common 4:3, 16:10 and 16:9 sizes; the game runs borderless at the one picked
const RESOLUTIONS: [(u32, u32); 12] = [
    (1024, 768), (1280, 720), (1280, 960), (1280, 1024), (1366, 768), (1440, 900),
    (1600, 900), (1680, 1050), (1920, 1080), (1920, 1200), (2560, 1440), (3840, 2160),
];

// the Vintage menu's palette (Vintage/menu/style.h) and the site's (site/style.css)
const BG: Color32 = Color32::from_rgb(0x0E, 0x11, 0x17);
const CARD: Color32 = Color32::from_rgb(0x12, 0x15, 0x1C);
const WELL: Color32 = Color32::from_rgb(0x0B, 0x0D, 0x12);
const RING: Color32 = Color32::from_rgb(0x20, 0x24, 0x2C);
const RING_HOVER: Color32 = Color32::from_rgb(0x34, 0x3C, 0x4C);
const CHIP: Color32 = Color32::from_rgb(0x17, 0x1C, 0x27);
const CHIP_HOVER: Color32 = Color32::from_rgb(0x1F, 0x26, 0x34);
const RULE: Color32 = Color32::from_rgb(0x1A, 0x1D, 0x24); // between a card's rows, as the menu's
const BUTTON: Color32 = Color32::from_rgb(0x0F, 0x12, 0x18); // the menu's button face
const BUTTON_HOVER: Color32 = Color32::from_rgb(0x16, 0x1A, 0x22);
const CARD_TITLE: Color32 = Color32::from_rgb(0x9A, 0xA0, 0xAB);
const TEXT: Color32 = Color32::from_rgb(0xD2, 0xD6, 0xDD);
const CLOUD: Color32 = Color32::from_rgb(0xF2, 0xF4, 0xF8);
const MUTED: Color32 = Color32::from_rgb(0x9A, 0xA4, 0xB8);
const DIM: Color32 = Color32::from_rgb(0x6E, 0x75, 0x82);
const ACCENT: Color32 = Color32::from_rgb(0x4C, 0x8D, 0xFF);
const ACCENT_HI: Color32 = Color32::from_rgb(0x6F, 0xA5, 0xFF);
const GOOD: Color32 = Color32::from_rgb(0x5C, 0xD6, 0x8A);
const BAD: Color32 = Color32::from_rgb(0xFF, 0x7F, 0x90);

const WINDOW: [f32; 2] = [470.0, 470.0]; // the layout's size, in points
const SCALE: f32 = 0.85; // the whole launcher drawn at 85%
const HOVER_TIME: f32 = 0.12;

fn main() -> eframe::Result {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title("Vintage")
            .with_icon(eframe::icon_data::from_png_bytes(include_bytes!("../icon.png")).expect("icon.png is a png"))
            .with_inner_size([WINDOW[0] * SCALE, WINDOW[1] * SCALE])
            .with_decorations(false)
            .with_transparent(true) // the panel draws its own rounded corners
            .with_resizable(false),
        ..Default::default()
    };
    eframe::run_native("Vintage", options, Box::new(|cc| Ok(Box::new(Launcher::new(cc)))))
}

struct Launcher {
    settings: game::Settings,
    game_ok: bool,
    dll_ok: bool,
    deps_ok: bool,
    status: Arc<Mutex<(String, bool)>>, // message, is error
    busy: Arc<Mutex<bool>>,
    opened: Option<f64>,   // when the window first drew, for the fade in
    shown: String,         // the status message on screen and when it changed, for its fade
    shown_at: f64,
}

impl Launcher {
    fn new(cc: &eframe::CreationContext) -> Self {
        install_fonts(&cc.egui_ctx);
        cc.egui_ctx.set_visuals(visuals());
        cc.egui_ctx.set_zoom_factor(SCALE);

        let settings = game::Settings::load();
        let mut launcher = Self {
            game_ok: false,
            dll_ok: false,
            deps_ok: false,
            settings,
            status: Arc::new(Mutex::new((String::new(), false))),
            busy: Arc::new(Mutex::new(false)),
            opened: None,
            shown: String::new(),
            shown_at: 0.0,
        };
        launcher.refresh();
        launcher
    }

    fn refresh(&mut self) {
        self.game_ok = game::is_legacy(&self.settings.game);
        self.dll_ok = self.settings.dll.is_file();
        self.deps_ok = self.game_ok && deps::check(&self.settings.game).ok();
        let message = if !self.game_ok {
            format!("Couldn't find the {BUILD} client. Browse to its csgo.exe.")
        } else if !self.dll_ok {
            "Couldn't find Vintage.dll. Put it next to the launcher or browse to it.".to_owned()
        } else if !self.deps_ok {
            "Dependencies are missing: press Install.".to_owned()
        } else {
            "Ready. Steam starts if it isn't running.".to_owned()
        };
        *self.status.lock().unwrap() = (message, !self.game_ok || !self.dll_ok);
    }

    fn set_status(status: &Arc<Mutex<(String, bool)>>, message: impl Into<String>, error: bool) {
        *status.lock().unwrap() = (message.into(), error);
    }

    // launch, or inject into the game that is already running
    fn go(&self, ctx: &egui::Context) {
        let status = self.status.clone();
        let busy = self.busy.clone();
        let settings = self.settings.clone();
        let ctx = ctx.clone();
        *busy.lock().unwrap() = true;
        std::thread::spawn(move || {
            let result = match game::running() {
                Some(running) => inject_running(&settings, running, &status),
                None => launch_and_inject(&settings, &status),
            };
            match result {
                Ok(message) => Self::set_status(&status, message, false),
                Err(message) => Self::set_status(&status, message, true),
            }
            *busy.lock().unwrap() = false;
            ctx.request_repaint();
        });
    }
}

fn inject_running(settings: &game::Settings, running: game::Running, status: &Arc<Mutex<(String, bool)>>) -> Result<String, String> {
    // Vintage unloads itself without -insecure; refuse here so the user knows why
    if !running.insecure {
        return Err("The running game wasn't started with -insecure. Close it and launch from here.".into());
    }
    if !running.legacy {
        return Err(format!("The running csgo.exe isn't the {BUILD} client."));
    }
    // as launch_and_inject: a game still starting fails Vintage's setup
    Launcher::set_status(status, "Waiting for the game to finish starting...", false);
    inject::wait_for_module(running.pid, "serverbrowser.dll", std::time::Duration::from_secs(90))?;
    Launcher::set_status(status, format!("Injecting into the running game (pid {})...", running.pid), false);
    inject::inject(running.pid, &settings.dll)?;
    Ok(format!("Injected into the running game (pid {}).", running.pid))
}

fn launch_and_inject(settings: &game::Settings, status: &Arc<Mutex<(String, bool)>>) -> Result<String, String> {
    // the pinned build only: the ready check can see a running game from a cache up to 2 s old
    if !game::is_legacy(&settings.game) {
        return Err("That csgo.exe isn't the 2018 legacy build (1.36.2.9).".to_owned());
    }
    game::ensure_steam(|message| Launcher::set_status(status, message, false))?;
    Launcher::set_status(status, "Starting the game...", false);
    let mut child = game::launch(settings)?;
    let pid = child.id();
    Launcher::set_status(status, "Waiting for the game window...", false);
    game::wait_for_window(pid)?;
    // serverbrowser.dll loads once the main menu is built, after the client's HUD that Vintage's setup needs
    Launcher::set_status(status, "Waiting for the game to finish starting...", false);
    inject::wait_for_module(pid, "serverbrowser.dll", std::time::Duration::from_secs(90))?;
    for left in (1..=2).rev() {
        Launcher::set_status(status, format!("Game is up, injecting in {left} s..."), false);
        std::thread::sleep(std::time::Duration::from_secs(1));
    }
    if !matches!(child.try_wait(), Ok(None)) {
        return Err("The game closed before Vintage could be injected.".to_owned());
    }
    inject::inject(pid, &settings.dll)?;
    Ok(format!("Injected (pid {pid}). Press Insert in game for the menu."))
}

impl eframe::App for Launcher {
    fn clear_color(&self, _visuals: &egui::Visuals) -> [f32; 4] {
        [0.0; 4]
    }

    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = &ui.ctx().clone();
        let busy = *self.busy.lock().unwrap();
        let running = game::running_cached(ctx);
        let now = ctx.input(|input| input.time);
        let open = ease(((now - *self.opened.get_or_insert(now)) / 0.25) as f32);

        let (message, error) = self.status.lock().unwrap().clone();
        if message != self.shown {
            self.shown = message.clone();
            self.shown_at = now;
        }
        let status_in = ease(((now - self.shown_at) / 0.22) as f32);

        egui::CentralPanel::default().frame(egui::Frame::new().fill(Color32::TRANSPARENT)).show(ui, |ui| {
            ui.set_opacity(open);
            let full = ui.max_rect();
            ui.painter().rect_filled(full, CornerRadius::same(14), BG);
            ui.painter().rect_stroke(full, CornerRadius::same(14), Stroke::new(1.0, RING), StrokeKind::Inside);

            // title bar, as the menu's header: the mark, a divider, the page in bold and where it sits, a framed
            // button at the right; drag anywhere on it to move the window
            let bar = Rect::from_min_size(full.min, Vec2::new(full.width(), 44.0));
            let drag = ui.interact(bar, ui.scope_id().with("drag"), Sense::click_and_drag());
            if drag.drag_started() {
                ctx.send_viewport_cmd(egui::ViewportCommand::StartDrag);
            }
            draw_mark(ui.painter(), Pos2::new(bar.left() + 18.0, bar.center().y - 7.0), 30.0 / 150.0, CLOUD, ACCENT);
            ui.painter().line_segment([Pos2::new(bar.left() + 60.0, bar.center().y - 10.0), Pos2::new(bar.left() + 60.0, bar.center().y + 10.0)],
                Stroke::new(1.0, RING));
            let title = ui.painter().text(Pos2::new(bar.left() + 72.0, bar.center().y), egui::Align2::LEFT_CENTER, "Launcher", bold(15.0), CLOUD);
            ui.painter().text(Pos2::new(title.right() + 8.0, bar.center().y + 1.0), egui::Align2::LEFT_CENTER, "Vintage Legacy", FontId::proportional(12.5), DIM);
            let close = Rect::from_center_size(Pos2::new(bar.right() - 30.0, bar.center().y), Vec2::splat(28.0));
            let close_response = ui.interact(close, ui.scope_id().with("close"), Sense::click());
            let close_t = ctx.animate_bool_with_time(close_response.id, close_response.hovered(), HOVER_TIME);
            ui.painter().rect_filled(close, CornerRadius::same(8), mix(BUTTON, BUTTON_HOVER, close_t));
            ui.painter().rect_stroke(close, CornerRadius::same(8), Stroke::new(1.0, mix(RING, RING_HOVER, close_t)), StrokeKind::Inside);
            // drawn, not a glyph: crisp at any scale
            let cross = Stroke::new(1.5, mix(MUTED, CLOUD, close_t));
            let c = close.center();
            ui.painter().line_segment([c + Vec2::new(-4.0, -4.0), c + Vec2::new(4.0, 4.0)], cross);
            ui.painter().line_segment([c + Vec2::new(4.0, -4.0), c + Vec2::new(-4.0, 4.0)], cross);
            if close_response.clicked() {
                ctx.send_viewport_cmd(egui::ViewportCommand::Close);
            }
            ui.painter().line_segment([Pos2::new(full.left() + 1.0, bar.bottom()), Pos2::new(full.right() - 1.0, bar.bottom())], Stroke::new(1.0, RULE));

            // ---- status rail: what is about to run, down the left side ----
            const RAIL_WIDTH: f32 = 168.0;
            let rail = Rect::from_min_max(Pos2::new(full.left() + 1.0, bar.bottom() + 1.0), Pos2::new(full.left() + RAIL_WIDTH, full.bottom() - 1.0));
            ui.painter().rect_filled(rail, CornerRadius { sw: 13, ..Default::default() }, WELL);
            ui.painter().line_segment([rail.right_top(), rail.right_bottom()], Stroke::new(1.0, RULE));
            ui.scope_builder(egui::UiBuilder::new().max_rect(rail.shrink2(Vec2::new(16.0, 14.0))), |ui| {
                ui.spacing_mut().item_spacing = Vec2::new(0.0, 12.0);
                section(ui, "STATUS");
                let width = ui.available_width();
                let vintage = dll_age(&self.settings.dll).filter(|_| self.dll_ok);
                info_cell(ui, width, "CLIENT", if self.game_ok { BUILD } else { "not found" }, tone(self.game_ok));
                info_cell(ui, width, "VINTAGE", vintage.as_deref().unwrap_or("not found"), tone(self.dll_ok));
                info_cell(ui, width, "EXTRAS", if self.deps_ok { "installed" } else { "missing" }, tone(self.deps_ok));
                info_cell(ui, width, "GAME", if running.is_some() { "running" } else { "not running" }, if running.is_some() { Tone::Accent } else { Tone::Neutral });
            });
            // what it is for, at the foot of the rail under a faint mark
            let foot = Pos2::new(rail.left() + 16.0, rail.bottom() - 18.0);
            draw_mark(ui.painter(), Pos2::new(foot.x, foot.y - 78.0), 0.3, CLOUD.gamma_multiply(0.35), ACCENT.gamma_multiply(0.45));
            ui.painter().text(Pos2::new(foot.x, foot.y - 40.0), egui::Align2::LEFT_CENTER, "CS:GO 2018", FontId::proportional(11.0), MUTED);
            ui.painter().text(Pos2::new(foot.x, foot.y - 24.0), egui::Align2::LEFT_CENTER, format!("build {BUILD}"), FontId::proportional(11.0), MUTED);
            ui.painter().circle_filled(Pos2::new(foot.x + 3.0, foot.y - 8.0), 2.5, GOOD);
            ui.painter().text(Pos2::new(foot.x + 10.0, foot.y - 8.0), egui::Align2::LEFT_CENTER, "insecure servers only", FontId::proportional(11.0), MUTED);

            // ---- right pane: setup at the top, launch and status at the bottom ----
            let pane = Rect::from_min_max(Pos2::new(rail.right() + 16.0, bar.bottom() + 14.0), Pos2::new(full.right() - 16.0, full.bottom() - 12.0));
            ui.scope_builder(egui::UiBuilder::new().max_rect(pane), |ui| {
                ui.spacing_mut().item_spacing = Vec2::new(8.0, 6.0);
                ui.spacing_mut().interact_size.y = 24.0;

                card().show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    section(ui, "SETUP");
                    if path_row(ui, "Client", &self.settings.game) {
                        if let Some(file) = rfd::FileDialog::new().add_filter("csgo.exe", &["exe"]).pick_file() {
                            self.settings.game = file;
                            self.settings.save();
                            self.refresh();
                        }
                    }
                    rule(ui);
                    if path_row(ui, "Vintage", &self.settings.dll) {
                        if let Some(file) = rfd::FileDialog::new().add_filter("Vintage.dll", &["dll"]).pick_file() {
                            self.settings.dll = file;
                            self.settings.save();
                            self.refresh();
                        }
                    }
                    rule(ui);
                    ui.horizontal(|ui| {
                        row_label(ui, "Resolution");
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            let current = (self.settings.width, self.settings.height);
                            egui::ComboBox::from_id_salt("resolution")
                                .selected_text(RichText::new(format!("{} × {}", current.0, current.1)).size(12.5))
                                .width(124.0)
                                .show_ui(ui, |ui| {
                                    for (w, h) in RESOLUTIONS {
                                        if ui.selectable_label(current == (w, h), format!("{w} × {h}")).clicked() && current != (w, h) {
                                            self.settings.width = w;
                                            self.settings.height = h;
                                            self.settings.save();
                                        }
                                    }
                                });
                        });
                    });
                    rule(ui);
                    ui.horizontal(|ui| {
                        row_label(ui, "Extras");
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            let install = chip(ui, "Install", self.game_ok && !busy);
                            ui.label(RichText::new("ESP font, D3DX9").size(11.5).color(DIM));
                            if install {
                                let result = deps::install(&self.settings.game);
                                self.refresh();
                                match result {
                                    Ok(message) => Self::set_status(&self.status, message, false),
                                    Err(message) => Self::set_status(&self.status, message, true),
                                }
                            }
                        });
                    });
                });

                // credits pinned to the pane's foot; launch and status sit just above them
                const CREDITS_HEIGHT: f32 = 54.0;
                const STATUS_HEIGHT: f32 = 36.0;
                const LAUNCH_HEIGHT: f32 = 44.0;
                let credits_area = Rect::from_min_max(Pos2::new(pane.left() + 2.0, pane.bottom() - CREDITS_HEIGHT), pane.right_bottom());
                let status_area = Rect::from_min_max(Pos2::new(pane.left(), credits_area.top() - 8.0 - STATUS_HEIGHT), Pos2::new(pane.right(), credits_area.top() - 8.0));
                let launch_area = Rect::from_min_max(Pos2::new(pane.left(), status_area.top() - 4.0 - LAUNCH_HEIGHT), Pos2::new(pane.right(), status_area.top() - 4.0));

                // ---- launch: painted by hand so it can glow, lift and press ----
                // injecting into a running game never uses the saved game path
                let ready = (self.game_ok || running.is_some()) && self.dll_ok && !busy;
                let response = ui.interact(launch_area, ui.scope_id().with("launch"), if ready { Sense::click() } else { Sense::hover() });
                let hover_t = ctx.animate_bool_with_time(response.id, ready && response.hovered(), 0.15);
                let ready_t = ctx.animate_bool_with_time(response.id.with("ready"), ready || busy, 0.2);
                let face_rect = if ready && response.is_pointer_button_down_on() { launch_area.shrink(1.5) } else { launch_area };
                for ring in 1..=3u8 {
                    ui.painter().rect_filled(face_rect.expand(f32::from(ring) * 2.0), CornerRadius::same(10 + ring * 2),
                        Color32::from_rgba_unmultiplied(0x4C, 0x8D, 0xFF, (16.0 * hover_t) as u8));
                }
                ui.painter().rect_filled(face_rect, CornerRadius::same(10), mix(CHIP, mix(ACCENT, ACCENT_HI, hover_t), ready_t));
                if ready_t < 1.0 {
                    ui.painter().rect_stroke(face_rect, CornerRadius::same(10), Stroke::new(1.0, mix(RING, Color32::TRANSPARENT, ready_t)), StrokeKind::Inside);
                }
                let label = if busy { "Working" } else if running.is_some() { "Inject into running game" } else { "Launch" };
                let ink = mix(DIM, Color32::WHITE, ready_t);
                let galley = ui.painter().layout_no_wrap(label.to_owned(), bold(14.0), ink);
                let left = face_rect.center().x - (12.0 + 10.0 + galley.size().x) * 0.5;
                let middle = face_rect.center().y;
                if busy {
                    draw_spinner(ui.painter(), Pos2::new(left + 6.0, middle), 6.5, now, ink);
                } else {
                    ui.painter().add(Shape::convex_polygon(
                        vec![Pos2::new(left + 1.0, middle - 6.0), Pos2::new(left + 11.0, middle), Pos2::new(left + 1.0, middle + 6.0)], ink, Stroke::NONE));
                }
                ui.painter().galley(Pos2::new(left + 22.0, middle - galley.size().y * 0.5), galley, ink);
                if response.clicked() {
                    self.go(ctx);
                }

                // ---- status: a dot and one line, easing in when it changes ----
                ui.scope_builder(egui::UiBuilder::new().max_rect(status_area.translate(Vec2::new(0.0, 2.0 + (1.0 - status_in) * 4.0))), |ui| {
                    ui.multiply_opacity(status_in);
                    ui.horizontal_top(|ui| {
                        let (dot, _) = ui.allocate_exact_size(Vec2::new(10.0, 17.0), Sense::hover());
                        let pulse = if busy { 0.55 + 0.45 * ((now * 5.0).sin() as f32) } else { 1.0 };
                        let color = if error { BAD } else if busy { ACCENT } else if self.game_ok && self.dll_ok { GOOD } else { DIM };
                        ui.painter().circle_filled(dot.center(), 3.5, color.gamma_multiply(pulse));
                        ui.add(egui::Label::new(RichText::new(&message).size(12.5).color(if error { BAD } else { MUTED })).wrap());
                    });
                });

                let credits = "Fonts: Smallest Pixel-7 by Style-7 (Sizenko Alexander), freeware for personal use. \
                    Pixel Operator by Jayvee Enaguas (CC0). Weapon icons from CS:GO, by Valve. d3dx9_43.dll by Microsoft.";
                ui.scope_builder(egui::UiBuilder::new().max_rect(credits_area), |ui| {
                    ui.spacing_mut().item_spacing.y = 0.0;
                    ui.label(RichText::new(credits).size(9.5).color(Color32::from_rgb(0x4E, 0x56, 0x66)));
                });
            });
        });

        // only while something is moving: the fade in, a status change, or work in progress
        if busy || open < 1.0 || status_in < 1.0 {
            ctx.request_repaint();
        }
    }
}

// ---- look ----

// Segoe UI, as the menu and the site use; without it egui's own font stays
fn install_fonts(ctx: &egui::Context) {
    let dir = PathBuf::from(std::env::var_os("WINDIR").unwrap_or_else(|| "C:\\Windows".into())).join("Fonts");
    let mut fonts = egui::FontDefinitions::default();
    for (name, file) in [("ui", "segoeui.ttf"), ("ui-bold", "seguisb.ttf")] {
        if let Ok(bytes) = std::fs::read(dir.join(file)) {
            fonts.font_data.insert(name.to_owned(), Arc::new(egui::FontData::from_owned(bytes)));
        }
    }
    let mut regular = fonts.families.get(&FontFamily::Proportional).cloned().unwrap_or_default();
    let mut heavy = regular.clone();
    if fonts.font_data.contains_key("ui") {
        regular.insert(0, "ui".to_owned());
        heavy.insert(0, "ui".to_owned());
    }
    if fonts.font_data.contains_key("ui-bold") {
        heavy.insert(0, "ui-bold".to_owned());
    }
    fonts.families.insert(FontFamily::Proportional, regular);
    fonts.families.insert(FontFamily::Name("bold".into()), heavy);
    ctx.set_fonts(fonts);
}

fn bold(size: f32) -> FontId {
    FontId::new(size, FontFamily::Name("bold".into()))
}

// egui's own widgets (the dropdown and its list) in the same skin as the hand-painted ones
fn visuals() -> egui::Visuals {
    let mut visuals = egui::Visuals::dark();
    visuals.panel_fill = Color32::TRANSPARENT;
    visuals.override_text_color = Some(TEXT);
    visuals.extreme_bg_color = WELL;
    visuals.window_fill = CARD;
    visuals.window_stroke = Stroke::new(1.0, RING_HOVER);
    visuals.window_corner_radius = CornerRadius::same(10);
    visuals.menu_corner_radius = CornerRadius::same(10);
    visuals.selection.bg_fill = Color32::from_rgba_unmultiplied(0x4C, 0x8D, 0xFF, 70);
    visuals.selection.stroke = Stroke::new(1.0, CLOUD);
    for (widget, fill, ring) in [
        (&mut visuals.widgets.inactive, CHIP, RING),
        (&mut visuals.widgets.hovered, CHIP_HOVER, RING_HOVER),
        (&mut visuals.widgets.active, CHIP_HOVER, RING_HOVER),
        (&mut visuals.widgets.open, CHIP_HOVER, RING_HOVER),
    ] {
        widget.bg_fill = fill;
        widget.weak_bg_fill = fill;
        widget.bg_stroke = Stroke::new(1.0, ring);
        widget.corner_radius = CornerRadius::same(7);
        widget.expansion = 0.0;
    }
    visuals
}

fn ease(t: f32) -> f32 {
    let t = t.clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

fn mix(from: Color32, to: Color32, t: f32) -> Color32 {
    let channel = |a: u8, b: u8| (f32::from(a) + (f32::from(b) - f32::from(a)) * t.clamp(0.0, 1.0)).round() as u8;
    Color32::from_rgba_premultiplied(channel(from.r(), to.r()), channel(from.g(), to.g()), channel(from.b(), to.b()), channel(from.a(), to.a()))
}

fn card() -> egui::Frame {
    egui::Frame::new().fill(CARD).stroke(Stroke::new(1.0, RING)).corner_radius(CornerRadius::same(10))
        .inner_margin(egui::Margin { left: 12, right: 12, top: 10, bottom: 10 })
}

// a card's title as the menu sets it: small capitals, spaced out, grey
fn section(ui: &mut egui::Ui, title: &str) {
    let (rect, _) = ui.allocate_exact_size(Vec2::new(ui.available_width(), 14.0), Sense::hover());
    let mut job = egui::text::LayoutJob::default();
    job.append(title, 0.0, egui::TextFormat { font_id: bold(10.5), color: CARD_TITLE, extra_letter_spacing: 1.8, ..Default::default() });
    let galley = ui.painter().layout_job(job);
    ui.painter().galley(Pos2::new(rect.left(), rect.center().y - galley.size().y * 0.5), galley, CARD_TITLE);
}

// the hairline between two rows of a card
fn rule(ui: &mut egui::Ui) {
    let (rect, _) = ui.allocate_exact_size(Vec2::new(ui.available_width(), 1.0), Sense::hover());
    ui.painter().line_segment([rect.left_center(), rect.right_center()], Stroke::new(1.0, RULE));
}

fn row_label(ui: &mut egui::Ui, label: &str) {
    let (rect, _) = ui.allocate_exact_size(Vec2::new(72.0, 26.0), Sense::hover());
    ui.painter().text(rect.left_center(), egui::Align2::LEFT_CENTER, label, FontId::proportional(13.0), TEXT);
}

// a small rounded button whose face and ring ease to their hover colours; true when clicked
fn chip(ui: &mut egui::Ui, text: &str, enabled: bool) -> bool {
    let ink = if enabled { TEXT } else { DIM };
    let galley = ui.painter().layout_no_wrap(text.to_owned(), FontId::proportional(12.0), ink);
    let (rect, response) = ui.allocate_exact_size(Vec2::new(galley.size().x + 22.0, 24.0), if enabled { Sense::click() } else { Sense::hover() });
    let t = ui.ctx().animate_bool_with_time(response.id, enabled && response.hovered(), HOVER_TIME);
    let rect = if enabled && response.is_pointer_button_down_on() { rect.shrink(1.0) } else { rect };
    ui.painter().rect_filled(rect, CornerRadius::same(7), mix(BUTTON, BUTTON_HOVER, t));
    ui.painter().rect_stroke(rect, CornerRadius::same(7), Stroke::new(1.0, mix(RING, RING_HOVER, t)), StrokeKind::Inside);
    ui.painter().galley(rect.center() - galley.size() * 0.5, galley, ink);
    response.clicked()
}

// one "label  path  [Browse]" row; true when Browse was clicked
fn path_row(ui: &mut egui::Ui, label: &str, path: &Path) -> bool {
    let mut browse = false;
    ui.horizontal(|ui| {
        row_label(ui, label);
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| browse = chip(ui, "Browse", true));
    });
    ui.add(egui::Label::new(RichText::new(path.display().to_string()).size(11.5).color(DIM)).truncate());
    browse
}

#[derive(Clone, Copy)]
enum Tone { Good, Bad, Accent, Neutral }

fn tone(ok: bool) -> Tone {
    if ok { Tone::Good } else { Tone::Bad }
}

// one fact in the details grid: a state tile, a small caption and the value under it
fn info_cell(ui: &mut egui::Ui, width: f32, caption: &str, value: &str, tone: Tone) {
    let (rect, _) = ui.allocate_exact_size(Vec2::new(width, 32.0), Sense::hover());
    let color = match tone { Tone::Good => GOOD, Tone::Bad => BAD, Tone::Accent => ACCENT, Tone::Neutral => DIM };
    let tile = Rect::from_center_size(Pos2::new(rect.left() + 12.0, rect.center().y), Vec2::splat(24.0));
    let painter = ui.painter();
    painter.rect_filled(tile, CornerRadius::same(7), WELL);
    painter.rect_stroke(tile, CornerRadius::same(7), Stroke::new(1.0, RING), StrokeKind::Inside);
    let c = tile.center();
    let pen = Stroke::new(1.8, color);
    match tone {
        Tone::Good => {
            painter.line_segment([c + Vec2::new(-5.0, 0.5), c + Vec2::new(-1.5, 4.0)], pen);
            painter.line_segment([c + Vec2::new(-1.5, 4.0), c + Vec2::new(5.5, -4.0)], pen);
        }
        Tone::Bad => {
            painter.line_segment([c + Vec2::new(-4.0, -4.0), c + Vec2::new(4.0, 4.0)], pen);
            painter.line_segment([c + Vec2::new(4.0, -4.0), c + Vec2::new(-4.0, 4.0)], pen);
        }
        Tone::Accent => {
            painter.circle_filled(c, 3.5, color);
            painter.circle_stroke(c, 7.0, Stroke::new(1.2, color.gamma_multiply(0.45)));
        }
        Tone::Neutral => {
            painter.circle_stroke(c, 4.0, Stroke::new(1.5, color));
        }
    }
    painter.text(Pos2::new(tile.right() + 9.0, rect.center().y - 7.0), egui::Align2::LEFT_CENTER, caption, bold(9.0), DIM);
    let ink = match tone { Tone::Bad => BAD, _ => CLOUD };
    painter.text(Pos2::new(tile.right() + 9.0, rect.center().y + 6.5), egui::Align2::LEFT_CENTER, value, bold(12.5), ink);
}

// how long ago Vintage.dll was built, from its modified time
fn dll_age(dll: &Path) -> Option<String> {
    let seconds = std::fs::metadata(dll).ok()?.modified().ok()?.elapsed().ok()?.as_secs();
    Some(match seconds {
        0..=59 => "built just now".to_owned(),
        60..=3599 => format!("built {} min ago", seconds / 60),
        3600..=86399 => format!("built {} h ago", seconds / 3600),
        _ => format!("built {} d ago", seconds / 86400),
    })
}

// the outline of a rounded rectangle, clockwise from the top right corner
fn draw_spinner(painter: &egui::Painter, centre: Pos2, radius: f32, time: f64, color: Color32) {
    let start = (time * 7.0) as f32;
    let points = (0..=24).map(|step| {
        let angle = start + step as f32 / 24.0 * 4.7;
        centre + Vec2::new(angle.cos(), angle.sin()) * radius
    }).collect();
    painter.add(Shape::line(points, Stroke::new(2.0, color)));
}

// the VL mark from the menu: V in one colour, L in the other (150 x 70 design units)
fn draw_mark(painter: &egui::Painter, origin: Pos2, scale: f32, v: Color32, l: Color32) {
    let at = |x: f32, y: f32| Pos2::new(origin.x + x * scale, origin.y + y * scale);
    for points in [
        vec![at(0.0, 0.0), at(24.0, 0.0), at(47.0, 50.0), at(34.0, 70.0)],
        vec![at(47.0, 50.0), at(70.0, 0.0), at(86.0, 0.0), at(54.0, 70.0)],
        vec![at(47.0, 50.0), at(54.0, 70.0), at(34.0, 70.0)],
    ] {
        painter.add(Shape::convex_polygon(points, v, Stroke::NONE));
    }
    for points in [
        vec![at(96.0, 0.0), at(112.0, 0.0), at(85.0, 56.0), at(63.0, 70.0)],
        vec![at(85.0, 56.0), at(150.0, 56.0), at(143.0, 70.0), at(63.0, 70.0)],
    ] {
        painter.add(Shape::convex_polygon(points, l, Stroke::NONE));
    }
}
