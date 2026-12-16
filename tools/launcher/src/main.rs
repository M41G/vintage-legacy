// Vintage launcher: finds the 2018 client (build 1.36.2.9), starts it with -insecure and injects
// Vintage.dll with a plain LoadLibrary call, or injects into an already running -insecure game.
// The same steps as scripts/play.ps1, in a window. No downloads, no updates, no stealth.
#![windows_subsystem = "windows"]

mod game;
mod inject;

use eframe::egui::{self, Color32, CornerRadius, FontId, Pos2, RichText, Sense, Shape, Stroke, Vec2};
use std::path::PathBuf;
use std::sync::{Arc, Mutex};

const BUILD: &str = "1.36.2.9";

// the Vintage menu's palette
const BG: Color32 = Color32::from_rgb(0x0F, 0x11, 0x16);
const HEADER: Color32 = Color32::from_rgb(0x16, 0x1A, 0x23);
const CARD: Color32 = Color32::from_rgb(0x18, 0x1B, 0x23);
const RING: Color32 = Color32::from_rgb(0x26, 0x2C, 0x38);
const RULE: Color32 = Color32::from_rgb(0x23, 0x29, 0x35);
const TEXT: Color32 = Color32::from_rgb(0xE9, 0xEC, 0xF2);
const DIM: Color32 = Color32::from_rgb(0x7D, 0x87, 0x9A);
const ACCENT: Color32 = Color32::from_rgb(0x4C, 0x8D, 0xFF);
const GOOD: Color32 = Color32::from_rgb(0x5C, 0xD6, 0x8A);
const BAD: Color32 = Color32::from_rgb(0xFF, 0x7F, 0x90);

fn main() -> eframe::Result {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_title("Vintage")
            .with_inner_size([460.0, 300.0])
            .with_decorations(false)
            .with_resizable(false),
        ..Default::default()
    };
    eframe::run_native("Vintage", options, Box::new(|cc| Ok(Box::new(Launcher::new(cc)))))
}

struct Launcher {
    settings: game::Settings,
    game_ok: bool,
    dll_ok: bool,
    status: Arc<Mutex<(String, bool)>>, // message, is error
    busy: Arc<Mutex<bool>>,
}

impl Launcher {
    fn new(cc: &eframe::CreationContext) -> Self {
        let mut visuals = egui::Visuals::dark();
        visuals.panel_fill = BG;
        visuals.override_text_color = Some(TEXT);
        cc.egui_ctx.set_visuals(visuals);

        let settings = game::Settings::load();
        let mut launcher = Self {
            game_ok: false,
            dll_ok: false,
            settings,
            status: Arc::new(Mutex::new((String::new(), false))),
            busy: Arc::new(Mutex::new(false)),
        };
        launcher.refresh();
        launcher
    }

    fn refresh(&mut self) {
        self.game_ok = game::is_legacy(&self.settings.game);
        self.dll_ok = self.settings.dll.is_file();
        let message = if !self.game_ok {
            format!("Couldn't find the {BUILD} client. Browse to its csgo.exe.")
        } else if !self.dll_ok {
            "Couldn't find Vintage.dll. Put it next to the launcher or browse to it.".to_owned()
        } else {
            "Ready. Steam must be running.".to_owned()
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
    Launcher::set_status(status, format!("Injecting into the running game (pid {})...", running.pid), false);
    inject::inject(running.pid, &settings.dll)?;
    Ok(format!("Injected into the running game (pid {}).", running.pid))
}

fn launch_and_inject(settings: &game::Settings, status: &Arc<Mutex<(String, bool)>>) -> Result<String, String> {
    Launcher::set_status(status, "Starting the game...", false);
    let pid = game::launch(settings)?;
    // Vintage doesn't wait for the game's DLLs: count from the window, as play.ps1 does
    Launcher::set_status(status, "Waiting for the game window...", false);
    game::wait_for_window(pid)?;
    for left in (1..=5).rev() {
        Launcher::set_status(status, format!("Window is up, injecting in {left} s..."), false);
        std::thread::sleep(std::time::Duration::from_secs(1));
    }
    inject::inject(pid, &settings.dll)?;
    Ok(format!("Injected (pid {pid}). Press Insert in game for the menu."))
}

impl eframe::App for Launcher {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        let ctx = &ui.ctx().clone();
        let busy = *self.busy.lock().unwrap();
        let running = game::running_cached(ctx);

        egui::CentralPanel::default().frame(egui::Frame::new().fill(BG)).show(ui, |ui| {
            let full = ui.max_rect();

            // title bar: drag to move, the VL mark, VINTAGE, close
            let bar = egui::Rect::from_min_size(full.min, Vec2::new(full.width(), 56.0));
            let painter = ui.painter();
            painter.rect_filled(bar, CornerRadius::ZERO, HEADER);
            painter.line_segment([Pos2::new(bar.left(), bar.bottom()), Pos2::new(bar.right(), bar.bottom())], Stroke::new(1.0, RULE));
            painter.rect_filled(egui::Rect::from_min_size(bar.min, Vec2::new(bar.width(), 2.0)), CornerRadius::ZERO, ACCENT);
            let drag = ui.interact(bar, ui.scope_id().with("drag"), Sense::click_and_drag());
            if drag.drag_started() {
                ctx.send_viewport_cmd(egui::ViewportCommand::StartDrag);
            }
            draw_mark(painter, Pos2::new(bar.left() + 18.0, bar.center().y - 8.4), 36.0 / 150.0);
            let divider = bar.left() + 18.0 + 36.0 + 14.0;
            painter.line_segment([Pos2::new(divider, bar.top() + 18.0), Pos2::new(divider, bar.bottom() - 18.0)], Stroke::new(1.0, RING));
            painter.text(Pos2::new(divider + 14.0, bar.center().y), egui::Align2::LEFT_CENTER, "VINTAGE", FontId::proportional(18.0), TEXT);
            painter.text(Pos2::new(divider + 102.0, bar.center().y + 2.0), egui::Align2::LEFT_CENTER, "legacy launcher", FontId::proportional(12.0), DIM);
            let close = egui::Rect::from_center_size(Pos2::new(bar.right() - 26.0, bar.center().y), Vec2::splat(28.0));
            let close_response = ui.interact(close, ui.scope_id().with("close"), Sense::click());
            // drawn, not a glyph: the bundled font has no cross
            let cross = Stroke::new(1.5, if close_response.hovered() { TEXT } else { DIM });
            let c = close.center();
            painter.line_segment([c + Vec2::new(-5.0, -5.0), c + Vec2::new(5.0, 5.0)], cross);
            painter.line_segment([c + Vec2::new(5.0, -5.0), c + Vec2::new(-5.0, 5.0)], cross);
            if close_response.clicked() {
                ctx.send_viewport_cmd(egui::ViewportCommand::Close);
            }

            // body
            let body = egui::Rect::from_min_max(Pos2::new(full.left() + 18.0, bar.bottom() + 16.0), Pos2::new(full.right() - 18.0, full.bottom() - 16.0));
            ui.scope_builder(egui::UiBuilder::new().max_rect(body), |ui| {
                ui.label(RichText::new("GAME").size(11.0).color(DIM));
                egui::Frame::new().fill(CARD).stroke(Stroke::new(1.0, RING)).corner_radius(CornerRadius::same(8)).inner_margin(12.0).show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    if path_row(ui, "Client", &self.settings.game, self.game_ok, if self.game_ok { BUILD } else { "not found" }) {
                        if let Some(file) = rfd::FileDialog::new().add_filter("csgo.exe", &["exe"]).pick_file() {
                            self.settings.game = file;
                            self.settings.save();
                            self.refresh();
                        }
                    }
                    ui.add_space(6.0);
                    if path_row(ui, "Vintage", &self.settings.dll, self.dll_ok, if self.dll_ok { "found" } else { "not found" }) {
                        if let Some(file) = rfd::FileDialog::new().add_filter("Vintage.dll", &["dll"]).pick_file() {
                            self.settings.dll = file;
                            self.settings.save();
                            self.refresh();
                        }
                    }
                    ui.add_space(6.0);
                    ui.horizontal(|ui| {
                        ui.label(RichText::new("Resolution").color(TEXT));
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            let height = ui.add(egui::DragValue::new(&mut self.settings.height).range(480..=4320));
                            ui.label(RichText::new("×").color(DIM));
                            let width = ui.add(egui::DragValue::new(&mut self.settings.width).range(640..=7680));
                            if height.changed() || width.changed() {
                                self.settings.save();
                            }
                        });
                    });
                });

                ui.add_space(14.0);
                let label = match &running {
                    Some(_) => "INJECT INTO RUNNING GAME",
                    None => "LAUNCH",
                };
                let ready = self.game_ok && self.dll_ok && !busy;
                // painted by hand so the label sits centred and the face lifts on hover
                let (rect, response) = ui.allocate_exact_size(Vec2::new(ui.available_width(), 42.0),
                    if ready { Sense::click() } else { Sense::hover() });
                let face = if !ready { RING } else if response.hovered() { Color32::from_rgb(0x6A, 0xA2, 0xFF) } else { ACCENT };
                ui.painter().rect_filled(rect, CornerRadius::same(8), face);
                ui.painter().text(rect.center(), egui::Align2::CENTER_CENTER, if busy { "WORKING..." } else { label },
                    FontId::proportional(15.0), if ready { Color32::WHITE } else { DIM });
                if response.clicked() {
                    self.go(ctx);
                }

                ui.add_space(10.0);
                let (message, error) = self.status.lock().unwrap().clone();
                ui.label(RichText::new(message).size(12.0).color(if error { BAD } else { DIM }));
            });
        });

        if busy {
            ctx.request_repaint_after(std::time::Duration::from_millis(200));
        }
    }
}

// one "label  path  status  [Browse]" row; true when Browse was clicked
fn path_row(ui: &mut egui::Ui, label: &str, path: &PathBuf, ok: bool, state: &str) -> bool {
    let mut browse = false;
    ui.horizontal(|ui| {
        let (rect, _) = ui.allocate_exact_size(Vec2::new(64.0, 20.0), Sense::hover());
        ui.painter().text(rect.left_center(), egui::Align2::LEFT_CENTER, label, FontId::proportional(14.0), TEXT);
        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
            browse = ui.add(egui::Button::new(RichText::new("Browse").size(12.0)).fill(Color32::from_rgb(0x1B, 0x20, 0x29))
                .stroke(Stroke::new(1.0, RING)).corner_radius(CornerRadius::same(6))).clicked();
            ui.label(RichText::new(state).size(12.0).color(if ok { GOOD } else { BAD }));
            let shown = path.display().to_string();
            ui.add(egui::Label::new(RichText::new(shown).size(11.0).color(DIM)).truncate());
        });
    });
    browse
}

// the VL mark from the menu: V in white, L in the accent (150 x 70 design units)
fn draw_mark(painter: &egui::Painter, origin: Pos2, scale: f32) {
    let at = |x: f32, y: f32| Pos2::new(origin.x + x * scale, origin.y + y * scale);
    let white = Color32::from_rgb(0xF2, 0xF4, 0xF8);
    for points in [
        vec![at(0.0, 0.0), at(24.0, 0.0), at(47.0, 50.0), at(34.0, 70.0)],
        vec![at(47.0, 50.0), at(70.0, 0.0), at(86.0, 0.0), at(54.0, 70.0)],
        vec![at(47.0, 50.0), at(54.0, 70.0), at(34.0, 70.0)],
    ] {
        painter.add(Shape::convex_polygon(points, white, Stroke::NONE));
    }
    for points in [
        vec![at(96.0, 0.0), at(112.0, 0.0), at(85.0, 56.0), at(63.0, 70.0)],
        vec![at(85.0, 56.0), at(150.0, 56.0), at(143.0, 70.0), at(63.0, 70.0)],
    ] {
        painter.add(Shape::convex_polygon(points, ACCENT, Stroke::NONE));
    }
}
