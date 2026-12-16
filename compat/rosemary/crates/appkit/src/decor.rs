//! Window chrome the runtime draws itself: the Mac-style titlebar a
//! client-side decorated window gets, the application's menu bar, and the
//! menus it opens.
//!
//! Drawing is `chrome`'s; this module decides which windows get what, keeps
//! the pixels each window's presentation path composites, answers the window
//! manager's hit tests, and runs menu tracking.

use std::cell::RefCell;
use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex, OnceLock};

use chrome::controls::{Controls, ControlsLayout, Icons};
use chrome::menu::{Item, Panel, PanelLayout};
use chrome::titlebar::{Bar, BarLayout, Lights, MenuTitle, Part};
use chrome::{Canvas, Point, Rect, Theme, View};
use objc::object::Id;
use objc::sel::Sel;
use static_init::dynamic;

/// `ROSEMARY_DECORATIONS`: `client` draws the titlebar here; `server` leaves
/// it to the host's window manager, and is the default away from macOS, where
/// a Mac titlebar drawn over a desktop that has its own is the wrong one.
pub const DECORATIONS_ENV: &str = "ROSEMARY_DECORATIONS";
/// `ROSEMARY_MENU`: `titlebar`, `strip` or `none`.
pub const MENU_ENV: &str = "ROSEMARY_MENU";
/// `ROSEMARY_WINDOW_CONTROLS`: a folder of the desktop's window-control
/// icons as PNG alpha masks. Without one the buttons are a Mac's lights.
pub const CONTROL_ICONS_ENV: &str = "ROSEMARY_WINDOW_CONTROLS";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Decorations {
    Client,
    Server,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MenuPlacement {
    /// In the titlebar, after the window buttons.
    Titlebar,
    /// In a row of its own under the titlebar.
    Strip,
    Hidden,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Config {
    pub decorations: Decorations,
    pub menu: MenuPlacement,
}

impl Config {
    /// The configuration the two variables' values ask for; anything
    /// unrecognised is the default, with a warning.
    pub fn parse(decorations: Option<&str>, menu: Option<&str>) -> Config {
        let warn = |name: &str, value: &str| {
            eprintln!("rosemary: appkit: {name}={value} is not recognised; using the default");
        };
        // macOS keeps the Mac titlebar: there it is the native one.
        let default_decorations = match cfg!(target_os = "macos") {
            true => Decorations::Client,
            false => Decorations::Server,
        };
        let decorations = match decorations.map(|v| v.trim().to_ascii_lowercase()) {
            None => default_decorations,
            Some(v) if v.is_empty() => default_decorations,
            Some(v) if v == "client" => Decorations::Client,
            Some(v) if v == "server" => Decorations::Server,
            Some(v) => {
                warn(DECORATIONS_ENV, &v);
                default_decorations
            }
        };
        let default_menu = match decorations {
            Decorations::Client => MenuPlacement::Titlebar,
            // The desktop draws the window and puts no menus in it, and a row
            // of its own is a bar over the program nobody asked for.
            Decorations::Server => MenuPlacement::Hidden,
        };
        let menu = match menu.map(|v| v.trim().to_ascii_lowercase()) {
            None => default_menu,
            Some(v) if v.is_empty() => default_menu,
            // There is no titlebar of this runtime's to put them in.
            Some(v) if v == "titlebar" => match decorations {
                Decorations::Client => MenuPlacement::Titlebar,
                Decorations::Server => MenuPlacement::Strip,
            },
            Some(v) if v == "strip" => MenuPlacement::Strip,
            Some(v) if v == "none" => MenuPlacement::Hidden,
            Some(v) => {
                warn(MENU_ENV, &v);
                default_menu
            }
        };
        Config { decorations, menu }
    }
}

pub fn config() -> Config {
    #[dynamic]
    static CONFIG: Config = {
        let read = |name| std::env::var(name).ok();
        let config = Config::parse(read(DECORATIONS_ENV).as_deref(), read(MENU_ENV).as_deref());
        match config.decorations == Decorations::Server && sdl3::desktop::active() {
            // No window manager decorates a window on the virtual desktop.
            true => {
                eprintln!(
                    "rosemary: appkit: {DECORATIONS_ENV}=server has no effect on the virtual \
                     desktop; using client"
                );
                Config::parse(None, read(MENU_ENV).as_deref())
            }
            false => config,
        }
    };
    *CONFIG
}

/// Whether the chrome is drawn dark. The chrome is the host's, not the
/// guest's, so it follows the desktop even though AppKit here answers Aqua.
static DARK: AtomicBool = AtomicBool::new(false);

fn theme_for(dark: bool) -> &'static Theme {
    static LIGHT: OnceLock<Theme> = OnceLock::new();
    static DARK_THEME: OnceLock<Theme> = OnceLock::new();
    match dark {
        true => DARK_THEME.get_or_init(Theme::dark),
        false => LIGHT.get_or_init(Theme::light),
    }
}

fn theme() -> &'static Theme {
    theme_for(DARK.load(Ordering::Relaxed))
}

/// Follow the desktop's theme; true when it flipped. An unknown theme keeps
/// the light chrome.
fn follow_system_theme() -> bool {
    let dark = sdl3::video::system_theme() == sdl3::video::SystemTheme::Dark;
    DARK.swap(dark, Ordering::Relaxed) != dark
}

/// Set what has to be decided before SDL's video subsystem starts.
pub(crate) fn install() {
    if config().decorations == Decorations::Client {
        // libdecor's GTK plugin loads GTK 3 into the process, which cannot
        // share it with the GTK 4 that WebKit loads. Nothing of libdecor's is
        // needed once the chrome is drawn here.
        sdl3::video::set_hint(sdl3::video::HINT_WAYLAND_ALLOW_LIBDECOR, c"0");
        sdl3::video::set_hint(sdl3::video::HINT_WAYLAND_PREFER_LIBDECOR, c"0");
    }
}

/// What a window's chrome is drawn from, read off the window.
#[derive(Clone, Debug, Default, PartialEq)]
pub(crate) struct Facts {
    pub sdl: usize,
    pub titled: bool,
    pub closable: bool,
    pub miniaturizable: bool,
    pub resizable: bool,
    pub panel: bool,
    pub fullscreen: bool,
    pub shown: bool,
    pub key: bool,
    pub title: String,
    /// `-titleVisibility` is `NSWindowTitleHidden`.
    pub title_hidden: bool,
    /// Straight RGBA the titlebar is filled with, for a window whose titlebar
    /// appears transparent; `None` draws the usual bar.
    pub titlebar_color: Option<[u8; 4]>,
    /// The guest draws this window's titlebar over the whole of its content.
    pub custom_titlebar: bool,
    /// Whether another window owns this one.
    pub child: bool,
    pub maximized: bool,
    /// Minimized: still a window of the desktop's, just not on screen.
    pub miniaturized: bool,
}

/// The height of chrome above a window's content, in points.
/// AppKit draws a utility panel's titlebar shorter than a window's.
fn titlebar_height(theme: &chrome::theme::Theme, panel: bool) -> f32 {
    match panel {
        true => theme.panel_titlebar_height,
        false => theme.titlebar_height,
    }
}

pub(crate) fn inset_for(config: Config, titled: bool, panel: bool, fullscreen: bool) -> f64 {
    if !titled || fullscreen {
        return 0.0;
    }
    let theme = theme();
    let titlebar = match config.decorations {
        Decorations::Client => titlebar_height(&theme, panel),
        Decorations::Server => 0.0,
    };
    let strip = match config.menu == MenuPlacement::Strip && !panel {
        true => theme.strip_height,
        false => 0.0,
    };
    f64::from(titlebar + strip)
}

fn rows(config: Config, facts: &Facts) -> (f32, f32) {
    let theme = theme();
    let inset = inset_for(config, facts.titled, facts.panel, facts.fullscreen) as f32;
    let titlebar = match config.decorations == Decorations::Client && inset > 0.0 {
        true => titlebar_height(&theme, facts.panel),
        false => 0.0,
    };
    (titlebar, inset - titlebar)
}

/// A window's chrome, painted: the top rows of its presentation.
pub struct Pixels {
    pub width: u32,
    pub height: u32,
    /// Premultiplied B, G, R, A, top row first.
    pub pixels: Vec<u8>,
    /// Changes whenever the pixels do.
    pub generation: u64,
    /// The radius of the window's rounded corners in pixels, or 0 for square
    /// ones. The top corners are already cut out of `pixels`; the bottom ones
    /// are the presenter's to cut.
    pub radius: f32,
    /// Whether these rows go over the guest's content rather than in place
    /// of it: a guest that drew its own titlebar keeps every pixel, and only
    /// the window buttons are drawn on top. The presenter cuts all four
    /// corners then, since the rows bring none of their own.
    pub over_content: bool,
    /// The buttons' span in pixels, as x and width, empty when there are none.
    /// The presenter samples the guest's frame there to tell how dark it is.
    pub band: (u32, u32),
}

/// How light the guest's frame is behind the buttons, 0 to 1, as the presenter
/// last sampled it. Written from whichever thread presents, read when the
/// buttons are repainted.
static BACKDROPS: Mutex<Option<HashMap<usize, f32>>> = Mutex::new(None);

/// Report how light `sdl`'s content is where its buttons sit.
pub fn note_backdrop(sdl: sdl3::Window, light: f32) {
    BACKDROPS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .get_or_insert_with(HashMap::new)
        .insert(sdl as usize, light.clamp(0.0, 1.0));
}

fn backdrop(sdl: sdl3::Window) -> Option<f32> {
    BACKDROPS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .as_ref()?
        .get(&(sdl as usize))
        .copied()
}

fn forget_backdrop(sdl: sdl3::Window) {
    if let Some(backdrops) = BACKDROPS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .as_mut()
    {
        backdrops.remove(&(sdl as usize));
    }
}

/// Whether the buttons on `sdl` are drawn for a dark backdrop. `was` is what
/// they were drawn for last, which a sample has to beat by a margin to flip:
/// text over a gradient would otherwise switch colour every frame.
fn backdrop_dark(sdl: sdl3::Window, was: bool) -> bool {
    let Some(light) = backdrop(sdl) else {
        return DARK.load(Ordering::Relaxed);
    };
    // Light and dark ink read equally well at a relative luminance of about
    // 0.179; the gap around it is what stops a gradient flickering.
    match was {
        true => light < 0.25,
        false => light < 0.13,
    }
}

/// Keyed by SDL window address, for whichever thread presents it.
static PIXELS: Mutex<Option<HashMap<usize, Arc<Pixels>>>> = Mutex::new(None);

/// The chrome to composite over the top of `sdl`, if it has any.
pub fn pixels(sdl: sdl3::Window) -> Option<Arc<Pixels>> {
    PIXELS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .as_ref()?
        .get(&(sdl as usize))
        .cloned()
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Row {
    Titlebar,
    Strip,
}

/// Where the window manager may move or resize a window from, for SDL's hit
/// test, in window points.
#[derive(Clone, Debug, Default)]
struct HitMap {
    width: f32,
    height: f32,
    /// Everything above this that is not a control drags the window.
    drag_bottom: f32,
    controls: Vec<Rect>,
    resizable: bool,
    /// The window's `wl_surface`, on Wayland.
    surface: usize,
}

static HIT_MAPS: Mutex<Option<HashMap<usize, HitMap>>> = Mutex::new(None);

/// How far in from a window's edge a drag resizes it.
const RESIZE_EDGE: f32 = 5.0;

unsafe extern "C" fn hit_test(
    window: sdl3::Window,
    point: *const sdl3::video::Point,
    _data: *mut std::ffi::c_void,
) -> sdl3::video::HitTestResult {
    use sdl3::video::HitTestResult as R;
    // SAFETY: SDL passes a live point for the duration of the call.
    let Some(point) = (unsafe { point.as_ref() }) else {
        return R::Normal;
    };
    let maps = HIT_MAPS.lock().unwrap_or_else(|e| e.into_inner());
    let Some(map) = maps.as_ref().and_then(|maps| maps.get(&(window as usize))) else {
        return R::Normal;
    };
    classify(map, window, point.x as f32, point.y as f32)
}

fn classify(map: &HitMap, window: sdl3::Window, x: f32, y: f32) -> sdl3::video::HitTestResult {
    use sdl3::video::HitTestResult as R;
    let maximized = sdl3::video::window_flags(window) & sdl3::video::flags::MAXIMIZED != 0;
    if map.resizable && !maximized {
        let left = x < RESIZE_EDGE;
        let right = x >= map.width - RESIZE_EDGE;
        let top = y < RESIZE_EDGE;
        let bottom = y >= map.height - RESIZE_EDGE;
        match (top, bottom, left, right) {
            (true, _, true, _) => return R::ResizeTopLeft,
            (true, _, _, true) => return R::ResizeTopRight,
            (_, true, true, _) => return R::ResizeBottomLeft,
            (_, true, _, true) => return R::ResizeBottomRight,
            (true, ..) => return R::ResizeTop,
            (_, true, ..) => return R::ResizeBottom,
            (_, _, true, _) => return R::ResizeLeft,
            (_, _, _, true) => return R::ResizeRight,
            _ => {}
        }
    }
    let at = Point::new(x, y);
    if y < map.drag_bottom && !map.controls.iter().any(|rect| rect.contains(at)) {
        return R::Draggable;
    }
    R::Normal
}

/// SDL windows a presenter shows opaque whatever their alpha, whose corners
/// therefore stay square.
static OPAQUE: Mutex<Vec<usize>> = Mutex::new(Vec::new());

/// `sdl` is presented through a path that ignores alpha from now on. Its
/// corners are drawn square: cut out, they would show black.
pub fn presented_opaque(sdl: sdl3::Window) {
    let mut opaque = OPAQUE.lock().unwrap_or_else(|e| e.into_inner());
    if !opaque.contains(&(sdl as usize)) {
        opaque.push(sdl as usize);
    }
}

/// Drop everything kept for an SDL window that is being destroyed: its
/// presenter goes with it, and its address may be reused.
pub(crate) fn destroyed(sdl: sdl3::Window) {
    forget_sdl(sdl);
    OPAQUE
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .retain(|opaque| *opaque != sdl as usize);
    OPAQUE_REGIONS.with(|regions| regions.borrow_mut().remove(&(sdl as usize)));
    CORNER_SHAPES.with(|shapes| shapes.borrow_mut().remove(&(sdl as usize)));
}

/// Whether a window's corners may be cut at all: a maximized or full-screen
/// window fills its space edge to edge.
fn can_round(sdl: sdl3::Window) -> bool {
    let flags = sdl3::video::window_flags(sdl);
    flags & (sdl3::video::flags::MAXIMIZED | sdl3::video::flags::FULLSCREEN) == 0
}

/// Whether a decorated window's corners are rounded: it has to be see-through
/// where they are cut, and a maximized window fills its space edge to edge.
fn rounds(sdl: sdl3::Window) -> bool {
    let flags = sdl3::video::window_flags(sdl);
    can_round(sdl)
        && flags & sdl3::video::flags::TRANSPARENT != 0
        && !OPAQUE
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .contains(&(sdl as usize))
}

/// The last press on a titlebar outside its controls, which the window
/// manager took for a drag, as (SDL window, x, y, milliseconds).
static LAST_TITLEBAR_PRESS: Mutex<Option<(usize, f32, f32, u64)>> = Mutex::new(None);

/// SDL's defaults for what makes two presses one double click.
const DOUBLE_CLICK_MILLISECONDS: u64 = 500;
const DOUBLE_CLICK_RADIUS: f32 = 32.0;

/// A press the window manager was handed at `x`, `y` of `sdl`; true when it
/// is the second of a double click, which zooms the window as a Mac's
/// titlebar does.
fn titlebar_pressed(sdl: sdl3::Window, x: f32, y: f32, time: u64) -> bool {
    let draggable = HIT_MAPS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .as_ref()
        .and_then(|maps| maps.get(&(sdl as usize)))
        .is_some_and(|map| classify(map, sdl, x, y) == sdl3::video::HitTestResult::Draggable);
    let mut last = LAST_TITLEBAR_PRESS
        .lock()
        .unwrap_or_else(|e| e.into_inner());
    let double = draggable
        && last.is_some_and(|(window, last_x, last_y, last_time)| {
            window == sdl as usize
                && time.wrapping_sub(last_time) <= DOUBLE_CLICK_MILLISECONDS
                && (x - last_x).hypot(y - last_y) <= DOUBLE_CLICK_RADIUS
        });
    *last = match draggable && !double {
        true => Some((sdl as usize, x, y, time)),
        false => None,
    };
    double
}

fn zoom(sdl: sdl3::Window) {
    let window = crate::event::object_for(sdl3::video::window_id(sdl));
    if !window.is_null() {
        send(window, "zoom:");
    }
}

/// SDL reported a press its hit test gave the window manager, which only X11
/// does; the pointer has not moved since.
pub(crate) fn hit_test_pressed(id: u32) {
    use std::time::Instant;
    static START: OnceLock<Instant> = OnceLock::new();
    // FIXME: only wayland and the virtual desktop support this for now
    if !sdl3::video::is_wayland() && !sdl3::desktop::active() {
        return;
    }
    let window = crate::event::object_for(id);
    let Some((x, y, _)) = sdl3::video::mouse_state() else {
        return;
    };
    if window.is_null() {
        return;
    }
    // SAFETY: a window this crate made.
    let sdl = unsafe { crate::window::sdl_window(window) };
    let time = START.get_or_init(Instant::now).elapsed().as_millis() as u64;
    if titlebar_pressed(sdl, x, y, time) {
        zoom(sdl);
    }
}

/// A double click on a titlebar whose zoom waits for the compositor to
/// finish the move its second press began, as (SDL window, when).
static PENDING_ZOOM: Mutex<Option<(usize, std::time::Instant)>> = Mutex::new(None);

/// How long after a double click the move it began may take to end for the
/// zoom still to happen. Longer, and the second press was the start of a drag.
const PENDING_ZOOM_LIMIT: std::time::Duration = std::time::Duration::from_millis(500);

/// The pointer events a Wayland compositor delivered since the last pump. SDL
/// never reports a press on a titlebar, so they are watched for separately.
///
/// The second press of a double click has already started an interactive
/// move by the time it is seen here, and a compositor asked to maximize a
/// window it is moving resizes it without maximizing it. So the zoom waits
/// for the move to end: the release, or the pointer coming back.
fn wayland_pointer_events() {
    use sdl3::wayland::PointerEvent;
    let sdl_for = |surface: usize| {
        HIT_MAPS
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .as_ref()
            .and_then(|maps| {
                maps.iter()
                    .find(|(_, map)| map.surface == surface)
                    .map(|(sdl, _)| *sdl)
            })
    };
    let mut pending = PENDING_ZOOM.lock().unwrap_or_else(|e| e.into_inner());
    for event in sdl3::wayland::take_events() {
        match event {
            PointerEvent::Press {
                surface,
                x,
                y,
                time,
            } => {
                *pending = sdl_for(surface).and_then(|sdl| {
                    titlebar_pressed(sdl as sdl3::Window, x, y, u64::from(time))
                        .then(|| (sdl, std::time::Instant::now()))
                });
            }
            PointerEvent::Release | PointerEvent::Enter { .. } => {
                if let Some((sdl, since)) = pending.take()
                    && since.elapsed() <= PENDING_ZOOM_LIMIT
                {
                    zoom(sdl as sdl3::Window);
                }
            }
        }
    }
    if pending.is_some_and(|(_, since)| since.elapsed() > PENDING_ZOOM_LIMIT) {
        *pending = None;
    }
}

/// One decorated window's chrome, as last painted.
struct Chrome {
    sdl: usize,
    size: (u32, u32),
    titlebar: Option<Bar>,
    strip: Option<Bar>,
    titlebar_layout: BarLayout,
    strip_layout: BarLayout,
    /// Where the strip starts, in points.
    strip_top: f32,
    hover: Option<(Row, Part)>,
    pressed: Option<(Row, Part)>,
    dark: bool,
    rounded: bool,
    /// Drawn for a full-screen window's reveal rather than over its top rows.
    revealed: bool,
    /// The height of the rows, in points.
    height: f32,
    pixels: Arc<Pixels>,
    generation: u64,
}

/// Keyed by `NSWindow` address. Touched only from the event pump.
static CHROMES: Mutex<Option<HashMap<usize, Chrome>>> = Mutex::new(None);

fn with_chromes<T>(f: impl FnOnce(&mut HashMap<usize, Chrome>) -> T) -> T {
    let mut chromes = CHROMES.lock().unwrap_or_else(|e| e.into_inner());
    f(chromes.get_or_insert_with(HashMap::new))
}

/// The main menu's items that show in the bar, and the titles they show.
///
/// The first is the application menu, which AppKit titles with the
/// application's name whatever the item itself says.
fn menu_titles() -> Vec<(Id, MenuTitle)> {
    let main = crate::menu::main_menu();
    if main.is_null() {
        return Vec::new();
    }
    crate::menu::shown_items(main)
        .into_iter()
        .enumerate()
        .map(|(at, item)| {
            let title = match at {
                0 => crate::metadata::name().to_string_lossy().into_owned(),
                _ => crate::menu::display_title(item),
            };
            let enabled = crate::menu::is_enabled_flag(item);
            (item, MenuTitle { title, enabled })
        })
        .collect()
}

fn models(config: Config, facts: &Facts, window: Id) -> (Option<Bar>, Option<Bar>) {
    let (titlebar_height, strip_height) = rows(config, facts);
    let menus: Vec<MenuTitle> = match config.menu == MenuPlacement::Hidden || facts.panel {
        true => Vec::new(),
        false => menu_titles().into_iter().map(|(_, title)| title).collect(),
    };
    let open = TRACKING.with(|tracking| {
        tracking
            .borrow()
            .as_ref()
            .filter(|t| t.window == window)
            .map(|t| (t.row, t.title))
    });
    // A window whose menu is open is still the one being worked in, even
    // when the host gave the menu the keyboard.
    let active = facts.key || open.is_some();
    // A titled window that can be neither closed, minimized nor zoomed shows
    // no window buttons at all on a Mac, rather than three disabled ones.
    let lights = (facts.closable || facts.miniaturizable || facts.resizable).then_some(Lights {
        closable: facts.closable,
        minimizable: facts.miniaturizable,
        zoomable: facts.resizable,
    });
    let titlebar = (titlebar_height > 0.0).then(|| Bar {
        title: facts.title.clone(),
        show_title: !facts.title_hidden,
        lights,
        background: facts
            .titlebar_color
            .map(|[r, g, b, a]| chrome::Color::rgba(r, g, b, f32::from(a) / 255.0)),
        menus: match strip_height > 0.0 {
            true => Vec::new(),
            false => menus.clone(),
        },
        active,
        open: open.and_then(|(row, title)| (row == Row::Titlebar).then_some(title)),
        separator: strip_height <= 0.0 && facts.titlebar_color.is_none(),
        ..Bar::default()
    });
    let strip = (strip_height > 0.0).then(|| Bar {
        menus,
        active,
        open: open.and_then(|(row, title)| (row == Row::Strip).then_some(title)),
        separator: true,
        ..Bar::default()
    });
    (titlebar, strip)
}

/// Bring every decorated window's chrome up to date, before the stores are
/// composed.
pub(crate) fn pump() {
    let config = config();
    wayland_pointer_events();
    if follow_system_theme() {
        repaint_menus();
    }
    let dark = DARK.load(Ordering::Relaxed);
    let mut live = Vec::new();
    let revealing = revealing_window();
    for window in crate::window::all() {
        let Some(mut facts) = crate::window::facts(window) else {
            continue;
        };
        // A full-screen window's chrome is drawn only while it slides in, as
        // if the window were not full screen, and shown in a popup of its own.
        let revealed = facts.fullscreen && revealing == Some(window);
        if revealed {
            facts.fullscreen = false;
            // AppKit disables minimizing a full-screen window.
            facts.miniaturizable = false;
        }
        let (titlebar_height, strip_height) = rows(config, &facts);
        if !facts.shown || titlebar_height + strip_height <= 0.0 {
            continue;
        }
        let sdl = facts.sdl as sdl3::Window;
        // Nothing of a minimized window's is redrawn: what it last showed
        // is what the desktop animates.
        if facts.miniaturized {
            live.push(window as usize);
            continue;
        }
        let (Some((width, height)), Some((pixel_width, _))) = (
            sdl3::video::window_size(sdl),
            sdl3::video::window_size_in_pixels(sdl),
        ) else {
            continue;
        };
        live.push(window as usize);
        let (mut titlebar, mut strip) = models(config, &facts, window);
        let scale = match width > 0 {
            true => pixel_width as f32 / width as f32,
            false => 1.0,
        };
        let inset = titlebar_height + strip_height;
        let rounded = config.decorations == Decorations::Client && rounds(sdl);
        let size = (
            pixel_width.max(1) as u32,
            (inset * scale).round().max(1.0) as u32,
        );
        let painted = with_chromes(|chromes| {
            let existing = chromes.get(&(window as usize));
            let (hover, pressed) = existing.map_or((None, None), |c| (c.hover, c.pressed));
            for (row, bar) in [(Row::Titlebar, &mut titlebar), (Row::Strip, &mut strip)] {
                if let Some(bar) = bar {
                    bar.hover = hover.filter(|(r, _)| *r == row).map(|(_, p)| p);
                    bar.pressed = pressed.filter(|(r, _)| *r == row).map(|(_, p)| p);
                }
            }
            let unchanged = existing.is_some_and(|c| {
                c.sdl == sdl as usize
                    && c.dark == dark
                    && c.rounded == rounded
                    && c.revealed == revealed
                    && c.size == size
                    && c.titlebar == titlebar
                    && c.strip == strip
            });
            if unchanged {
                return None;
            }
            let theme = theme();
            let points = width as f32;
            let titlebar_layout = titlebar.as_ref().map_or_else(BarLayout::default, |bar| {
                bar.layout(Rect::new(0.0, 0.0, points, titlebar_height), theme)
            });
            let strip_layout = strip.as_ref().map_or_else(BarLayout::default, |bar| {
                bar.layout(Rect::new(0.0, titlebar_height, points, strip_height), theme)
            });
            let mut pixels = vec![0u8; size.0 as usize * size.1 as usize * 4];
            {
                let mut canvas = Canvas::new(
                    &mut pixels,
                    size.0 as usize,
                    size.1 as usize,
                    size.0 as usize * 4,
                    scale,
                );
                if let Some(bar) = &titlebar {
                    bar.paint(&mut canvas, &titlebar_layout, theme);
                }
                if let Some(bar) = &strip {
                    bar.paint(&mut canvas, &strip_layout, theme);
                }
            }
            let radius = match rounded {
                true => theme.window_corner_radius * scale,
                false => 0.0,
            };
            chrome::corners::clip(
                &mut pixels,
                size.0 as usize,
                size.1 as usize,
                size.0 as usize * 4,
                radius,
                true,
                false,
            );
            let generation = existing.map_or(1, |c| c.generation + 1);
            let controls: Vec<Rect> = titlebar_layout
                .parts
                .iter()
                .chain(&strip_layout.parts)
                .map(|(_, rect)| *rect)
                .collect();
            let pixels = Arc::new(Pixels {
                width: size.0,
                height: size.1,
                pixels,
                generation,
                radius,
                over_content: false,
                band: (0, 0),
            });
            chromes.insert(
                window as usize,
                Chrome {
                    sdl: sdl as usize,
                    size,
                    titlebar,
                    strip,
                    titlebar_layout,
                    strip_layout,
                    strip_top: titlebar_height,
                    hover,
                    pressed,
                    dark,
                    rounded,
                    revealed,
                    height: inset,
                    pixels: pixels.clone(),
                    generation,
                },
            );
            Some((pixels, controls))
        });
        let Some((pixels, controls)) = painted else {
            continue;
        };
        if revealed {
            // The content fills the window; nothing is composited over it.
            forget_sdl(sdl);
            continue;
        }
        PIXELS
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .get_or_insert_with(HashMap::new)
            .insert(sdl as usize, pixels);
        if config.decorations == Decorations::Client {
            let wayland = sdl3::video::wayland_surface(sdl);
            if let Some((display, _)) = wayland {
                sdl3::wayland::watch(display);
            }
            let map = HitMap {
                width: width as f32,
                height: height as f32,
                drag_bottom: inset,
                controls,
                resizable: facts.resizable,
                surface: wayland.map_or(0, |(_, surface)| surface as usize),
            };
            let fresh = HIT_MAPS
                .lock()
                .unwrap_or_else(|e| e.into_inner())
                .get_or_insert_with(HashMap::new)
                .insert(sdl as usize, map)
                .is_none();
            if fresh {
                sdl3::video::set_window_hit_test(sdl, Some(hit_test));
            }
        }
        crate::backing::chrome_changed(sdl);
    }
    // Windows that closed, lost their titlebar or went full screen.
    let gone: Vec<(usize, usize)> = with_chromes(|chromes| {
        let gone: Vec<(usize, usize)> = chromes
            .iter()
            .filter(|(window, _)| !live.contains(window))
            .map(|(window, chrome)| (*window, chrome.sdl))
            .collect();
        for (window, _) in &gone {
            chromes.remove(window);
        }
        gone
    });
    for (_, sdl) in gone {
        forget_sdl(sdl as sdl3::Window);
    }
    step_buttons();
    step_reveal();
}

/// Drop everything kept for an SDL window, before it is destroyed or when it
/// no longer has chrome.
pub(crate) fn forget_sdl(sdl: sdl3::Window) {
    forget_backdrop(sdl);
    let had_pixels = PIXELS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .as_mut()
        .and_then(|pixels| pixels.remove(&(sdl as usize)))
        .is_some();
    let had_map = HIT_MAPS
        .lock()
        .unwrap_or_else(|e| e.into_inner())
        .as_mut()
        .and_then(|maps| maps.remove(&(sdl as usize)))
        .is_some();
    if had_map {
        sdl3::video::set_window_hit_test(sdl, None);
    }
    if had_pixels {
        crate::backing::chrome_changed(sdl);
    }
}

/// Which row and part of a window's chrome a point in window points is on.
fn locate(window: Id, x: f32, y: f32) -> Option<(Row, Option<Part>)> {
    with_chromes(|chromes| {
        let chrome = chromes.get(&(window as usize))?;
        let point = Point::new(x, y);
        let in_titlebar = chrome.titlebar.is_some() && y < chrome.strip_top;
        let in_strip = chrome.strip.is_some()
            && y >= chrome.strip_top
            && y < chrome.strip_layout.bounds.bottom();
        match (in_titlebar, in_strip) {
            (true, _) => Some((
                Row::Titlebar,
                chrome
                    .titlebar
                    .as_ref()
                    .and_then(|bar| bar.hit(&chrome.titlebar_layout, point)),
            )),
            (_, true) => Some((
                Row::Strip,
                chrome
                    .strip
                    .as_ref()
                    .and_then(|bar| bar.hit(&chrome.strip_layout, point)),
            )),
            _ => None,
        }
    })
}

fn set_hover(window: Id, hover: Option<(Row, Part)>) {
    with_chromes(|chromes| {
        if let Some(chrome) = chromes.get_mut(&(window as usize)) {
            chrome.hover = hover;
        }
    });
}

fn set_pressed(window: Id, pressed: Option<(Row, Part)>) -> Option<(Row, Part)> {
    with_chromes(|chromes| {
        chromes
            .get_mut(&(window as usize))
            .and_then(|chrome| std::mem::replace(&mut chrome.pressed, pressed))
    })
}

fn part_rect(window: Id, row: Row, part: Part) -> Option<Rect> {
    with_chromes(|chromes| {
        let chrome = chromes.get(&(window as usize))?;
        match row {
            Row::Titlebar => chrome.titlebar_layout.rect_of(part),
            Row::Strip => chrome.strip_layout.rect_of(part),
        }
    })
}

/// Pointer motion; true when the chrome took it and the guest must not see
/// it.
pub(crate) fn pointer_moved(id: u32, x: f32, y: f32) -> bool {
    if tracking_popup(id) {
        tracking_motion(id, x, y);
        return true;
    }
    let (window, y) = match reveal_of_popup(id) {
        Some((window, offset)) => (window, y + offset),
        None => {
            let window = crate::event::object_for(id);
            if window.is_null() {
                return false;
            }
            // Under the reveal the chrome is the popup's, and the rest is
            // the guest's.
            if crate::window::is_full_screen_titled(window) {
                full_screen_pointer(window, y);
                return false;
            }
            (window, y)
        }
    };
    if has_buttons(window) {
        return buttons_pointer_moved(window, x, y);
    }
    let Some((row, part)) = locate(window, x, y) else {
        set_hover(window, None);
        return false;
    };
    let hover = part.map(|part| (row, part));
    set_hover(window, hover);
    // With a menu open, moving across the other titles opens theirs.
    if let Some((row, Part::Menu(title))) = hover
        && tracking_window() == Some(window)
        && tracking_title() != Some((row, title))
    {
        open_menu(window, row, title);
    }
    true
}

/// Whether `id` is one of the chrome's own popups: an open menu or the
/// full-screen reveal.
pub(crate) fn is_chrome_popup(id: u32) -> bool {
    tracking_popup(id) || reveal_of_popup(id).is_some()
}

/// The pointer left a window.
pub(crate) fn pointer_left(id: u32) {
    let buttons = crate::event::object_for(id);
    if !buttons.is_null() {
        set_button_state(buttons, None, Some(None));
    }
    let window = match reveal_of_popup(id) {
        Some((window, _)) => window,
        None => crate::event::object_for(id),
    };
    if !window.is_null() {
        set_hover(window, None);
    }
}

/// A button press or release; true when the chrome took it.
pub(crate) fn pointer_button(id: u32, button: u8, down: bool, clicks: u8, x: f32, y: f32) -> bool {
    const LEFT: u8 = 1;
    const RIGHT: u8 = 3;
    if tracking_popup(id) {
        if !down && button == LEFT {
            tracking_release(id, x, y);
        }
        return true;
    }
    let (window, located) = match reveal_of_popup(id) {
        Some((window, offset)) => (window, locate(window, x, y + offset)),
        None => {
            let window = crate::event::object_for(id);
            let located = match window.is_null() || crate::window::is_full_screen_titled(window) {
                true => None,
                false => locate(window, x, y),
            };
            (window, located)
        }
    };
    if has_buttons(window) {
        return buttons_pointer_button(window, button, down, x, y);
    }
    let full_screen = crate::window::is_full_screen_titled(window);
    // A press anywhere but on a menu title ends menu tracking, and does
    // nothing else: it is the click that dismisses the menu.
    if down && tracking_window().is_some() {
        let on_title = matches!(located, Some((_, Some(Part::Menu(_) | Part::Overflow(_)))));
        if !on_title {
            close_menus();
            return true;
        }
    }
    let Some((row, part)) = located else {
        // A release that started in the chrome still belongs to it.
        return !down && set_pressed(window, None).is_some();
    };
    match (down, part) {
        (true, Some(part @ (Part::Close | Part::Minimize | Part::Zoom))) if button == LEFT => {
            set_pressed(window, Some((row, part)));
        }
        (true, Some(Part::Menu(title))) if button == LEFT => {
            match tracking_title() == Some((row, title)) && tracking_window() == Some(window) {
                true => close_menus(),
                false => open_menu(window, row, title),
            }
        }
        (true, Some(Part::Overflow(first))) if button == LEFT => {
            match tracking_window() == Some(window) {
                true => close_menus(),
                false => open_overflow(window, row, first),
            }
        }
        (true, None) if button == LEFT && clicks >= 2 && row == Row::Titlebar && !full_screen => {
            send(window, "zoom:");
        }
        (true, None) if button == RIGHT && row == Row::Titlebar && !full_screen => {
            // SAFETY: a window this crate made.
            let sdl = unsafe { crate::window::sdl_window(window) };
            sdl3::video::show_window_system_menu(sdl, x as i32, y as i32);
        }
        (false, part) => {
            let pressed = set_pressed(window, None);
            if let (Some((_, pressed)), Some(part)) = (pressed, part)
                && pressed == part
            {
                match part {
                    Part::Close => send(window, "performClose:"),
                    Part::Minimize => send(window, "performMiniaturize:"),
                    // A full-screen window's green button leaves full screen.
                    Part::Zoom if full_screen => send(window, "toggleFullScreen:"),
                    Part::Zoom => send(window, "performZoom:"),
                    _ => {}
                }
            }
        }
        _ => {}
    }
    true
}

/// Send `-selector:` with the window as sender, through the real dispatch
/// so a subclass's override runs.
fn send(window: Id, selector: &str) {
    // SAFETY: every selector sent here is `void (id, SEL, id)` on NSWindow.
    unsafe {
        let f: unsafe extern "C" fn(Id, Sel, Id) = std::mem::transmute(objc::msg::entry());
        f(window, objc::sel::get(selector), window);
    }
}

/// A key while a menu is open; true when the menu took it.
pub(crate) fn key(scancode: u32, down: bool) -> bool {
    use sdl3::keycodes::scancode as sc;
    if tracking_window().is_none() {
        return false;
    }
    if !down {
        return true;
    }
    match scancode {
        sc::ESCAPE => close_menus(),
        sc::UP => move_highlight(-1),
        sc::DOWN => move_highlight(1),
        sc::RIGHT => enter_or_next(1),
        sc::LEFT => leave_or_next(-1),
        sc::RETURN | sc::KP_ENTER | sc::SPACE => choose_highlighted(),
        _ => {}
    }
    true
}

/// A window was asked to close; true when it was one of the menus'.
pub(crate) fn window_closed(id: u32) -> bool {
    if tracking_popup(id) {
        close_menus();
        return true;
    }
    // A compositor dismissing the reveal's popup.
    if reveal_of_popup(id).is_some() {
        end_reveal();
        return true;
    }
    false
}

/// Focus moved to a window of the program's other than the one tracking a
/// menu, which is the program being used elsewhere.
pub(crate) fn focus_changed(id: u32, gained: bool) {
    if !gained || tracking_popup(id) {
        return;
    }
    let window = crate::event::object_for(id);
    if !window.is_null() && tracking_window().is_some_and(|tracking| tracking != window) {
        close_menus();
    }
}

// The full-screen reveal: a full-screen window has no chrome until the
// pointer reaches the top of the screen, when its titlebar slides down over
// the content as a Mac's does. It is a popup of its own rather than rows of
// the window's presentation, so it neither disturbs the content under it nor
// waits for the guest to present a frame, which a game may not do while idle.

/// How near the top of a full-screen window the pointer reveals the chrome,
/// in points.
const REVEAL_EDGE: f32 = 3.0;

/// How long the chrome takes to slide all the way in or out.
const REVEAL_SECONDS: f32 = 0.25;

struct Reveal {
    window: Id,
    /// Whether the pointer wants the chrome shown.
    wanted: bool,
    /// How far in the chrome has slid, from 0 to 1, linear in time.
    progress: f32,
    last: std::time::Instant,
    popup: Option<(sdl3::Window, u32)>,
    /// The chrome generation and height in points the popup last showed.
    shown: (u64, i32),
    /// The visible height in points, from the last step.
    visible: i32,
}

thread_local! {
    static REVEAL: RefCell<Option<Reveal>> = const { RefCell::new(None) };
}

/// The window whose chrome is revealed or on its way in or out.
fn revealing_window() -> Option<Id> {
    REVEAL.with(|r| r.borrow().as_ref().map(|r| r.window))
}

/// The window a reveal popup belongs to, and how far its top is below the
/// top of the chrome, in points.
fn reveal_of_popup(id: u32) -> Option<(Id, f32)> {
    let (window, visible) = REVEAL.with(|r| {
        let r = r.borrow();
        let r = r.as_ref()?;
        (r.popup?.1 == id).then_some((r.window, r.visible))
    })?;
    let height = with_chromes(|chromes| chromes.get(&(window as usize)).map(|c| c.height))?;
    Some((window, height - visible as f32))
}

/// The reveal's popup, for a script to drive.
pub(crate) fn reveal_popup() -> Option<sdl3::Window> {
    REVEAL.with(|r| r.borrow().as_ref()?.popup.map(|(popup, _)| popup))
}

/// Pointer motion over a full-screen window's content, at `y` points from
/// its top: at the top edge the chrome slides in, and once the pointer is
/// below it again the chrome slides out.
fn full_screen_pointer(window: Id, y: f32) {
    if inset_for(config(), true, false, false) <= 0.0 {
        return;
    }
    // SAFETY: a window this crate made.
    let sdl = unsafe { crate::window::sdl_window(window) };
    // A game that has taken the pointer, or a drag in progress, is not
    // reaching for the chrome.
    let held = sdl3::video::mouse_state().is_some_and(|(_, _, buttons)| buttons != 0);
    let captured = sdl3::video::relative_mouse_mode(sdl);
    let height = with_chromes(|chromes| chromes.get(&(window as usize)).map(|c| c.height));
    REVEAL.with(|r| {
        let mut r = r.borrow_mut();
        match r.as_mut().filter(|r| r.window == window) {
            Some(reveal) => {
                if y < REVEAL_EDGE && !captured && !held {
                    reveal.wanted = true;
                } else if height.is_some_and(|height| y >= height) {
                    reveal.wanted = false;
                }
            }
            None if y < REVEAL_EDGE && !captured && !held => {
                if let Some(old) = r.take() {
                    destroy_reveal(old);
                }
                *r = Some(Reveal {
                    window,
                    wanted: true,
                    progress: 0.0,
                    last: std::time::Instant::now(),
                    popup: None,
                    shown: (0, 0),
                    visible: 0,
                });
            }
            None => {}
        }
    });
}

/// Take the reveal down at once.
fn end_reveal() {
    if let Some(reveal) = REVEAL.with(|r| r.borrow_mut().take()) {
        destroy_reveal(reveal);
    }
}

fn destroy_reveal(reveal: Reveal) {
    if let Some((popup, _)) = reveal.popup {
        sdl3::video::destroy_window(popup);
    }
    if tracking_window() == Some(reveal.window) {
        close_menus();
    }
    set_hover(reveal.window, None);
    set_pressed(reveal.window, None);
}

/// Move `progress` toward `wanted` by `seconds` of sliding.
fn advance(progress: f32, wanted: bool, seconds: f32) -> f32 {
    let step = seconds / REVEAL_SECONDS;
    match wanted {
        true => (progress + step).min(1.0),
        false => (progress - step).max(0.0),
    }
}

/// How much of `height` points of chrome shows `progress` of the way in:
/// eased at both ends, and never nothing while it is on its way.
fn visible_height(progress: f32, height: f32) -> i32 {
    let eased = progress * progress * (3.0 - 2.0 * progress);
    ((eased * height).round() as i32).clamp(1, height.ceil().max(1.0) as i32)
}

/// Slide the reveal one step and show it, once per pump after the chrome is
/// painted.
fn step_reveal() {
    let Some(window) = revealing_window() else {
        return;
    };
    let facts = crate::window::facts(window);
    let chrome = with_chromes(|chromes| {
        chromes
            .get(&(window as usize))
            .filter(|c| c.revealed)
            .map(|c| (c.pixels.clone(), c.height))
    });
    // The window left full screen, closed or was hidden.
    let (Some(facts), Some((pixels, height))) = (facts, chrome) else {
        end_reveal();
        return;
    };
    if !facts.fullscreen || !facts.shown {
        end_reveal();
        return;
    }
    let sdl = facts.sdl as sdl3::Window;
    let Some((width, _)) = sdl3::video::window_size(sdl) else {
        return;
    };
    // A menu hanging from the chrome keeps it in.
    let menu_open = tracking_window() == Some(window);
    let done = REVEAL.with(|r| {
        let mut r = r.borrow_mut();
        let Some(reveal) = r.as_mut() else {
            return false;
        };
        let now = std::time::Instant::now();
        let seconds = now.duration_since(reveal.last).as_secs_f32();
        reveal.last = now;
        reveal.progress = advance(reveal.progress, reveal.wanted || menu_open, seconds);
        if reveal.progress <= 0.0 {
            return true;
        }
        let visible = visible_height(reveal.progress, height);
        reveal.visible = visible;
        let popup = match reveal.popup {
            Some((popup, _)) => {
                if sdl3::video::window_size(popup) != Some((width, visible)) {
                    sdl3::video::set_window_size(popup, width, visible);
                }
                popup
            }
            None => {
                // Not focusable: the keyboard stays with the game under it.
                let flags = sdl3::video::flags::POPUP_MENU
                    | sdl3::video::flags::NOT_FOCUSABLE
                    | sdl3::video::flags::HIGH_PIXEL_DENSITY;
                let Some(popup) =
                    sdl3::video::create_popup_window(sdl, 0, 0, width, visible, flags)
                else {
                    crate::window::trace(format_args!(
                        "the full-screen reveal could not be made: {}",
                        sdl3::error()
                    ));
                    return true;
                };
                reveal.popup = Some((popup, sdl3::video::window_id(popup)));
                reveal.shown = (0, 0);
                popup
            }
        };
        if reveal.shown != (pixels.generation, visible) {
            reveal.shown = (pixels.generation, visible);
            paint_reveal(popup, &pixels);
        }
        false
    });
    if done {
        end_reveal();
    }
}

/// Show the bottom rows of the chrome that fit in the popup: the chrome
/// slides down from above the top of the screen.
fn paint_reveal(popup: sdl3::Window, chrome: &Pixels) {
    sdl3::video::present_window(popup, |surface| {
        let rows = (surface.height.max(0) as usize).min(chrome.height as usize);
        let columns = (surface.width.max(0) as usize).min(chrome.width as usize);
        let skip = chrome.height as usize - rows;
        let length = surface.pitch as usize * surface.height.max(0) as usize;
        // SAFETY: SDL reported `pitch` bytes per row for `height` rows, and
        // the surface is locked for the duration of this call.
        let pixels = unsafe { std::slice::from_raw_parts_mut(surface.pixels, length) };
        for row in 0..rows {
            let from = (skip + row) * chrome.width as usize * 4;
            let to = row * surface.pitch as usize;
            pixels[to..to + columns * 4].copy_from_slice(&chrome.pixels[from..from + columns * 4]);
        }
        dump_popup("reveal", sdl3::video::window_id(popup), surface, pixels);
        rows > 0 && columns > 0
    });
}

/// The radius `sdl`'s corners are cut to, in pixels; 0 for square ones.
pub fn corner_radius(sdl: sdl3::Window) -> f32 {
    pixels(sdl).map_or(0.0, |chrome| chrome.radius.max(0.0))
}

// What each window's opaque region and corner shape were last set from, so
// each is set again only when it would say something different.
thread_local! {
    static OPAQUE_REGIONS: RefCell<HashMap<usize, (i32, i32, i32)>> =
        RefCell::new(HashMap::new());
    static CORNER_SHAPES: RefCell<HashMap<usize, (i32, i32, i32)>> =
        RefCell::new(HashMap::new());
}

/// Whether the host cuts a window's corners out of its frame rather than
/// showing the alpha painted into them. X11 has no alpha for a window its
/// compositor does not redirect.
fn shapes_windows() -> bool {
    !sdl3::video::is_wayland() && !sdl3::desktop::active()
}

/// A rounded rectangle as rows, for a path that cannot blend its edges.
fn rounded_bands(width: i32, height: i32, radius: f32) -> Vec<sdl3::Rect> {
    let rect = |x, y, w, h| sdl3::Rect { x, y, w, h };
    let spans = chrome::corners::outside(radius);
    let rows = spans.len() as i32;
    if rows == 0 || width <= 2 * rows || height <= 2 * rows {
        return vec![rect(0, 0, width, height)];
    }
    let mut bands = Vec::with_capacity(spans.len() * 2 + 1);
    for (row, cut) in spans.iter().enumerate() {
        let (row, cut) = (row as i32, *cut as i32);
        bands.push(rect(cut, row, width - 2 * cut, 1));
    }
    bands.push(rect(0, rows, width, height - 2 * rows));
    for (row, cut) in spans.iter().enumerate() {
        let (row, cut) = (row as i32, *cut as i32);
        bands.push(rect(cut, height - 1 - row, width - 2 * cut, 1));
    }
    bands
}

/// Cut a window's corners out of its frame, where that is how they are cut.
fn sync_corner_shape(sdl: sdl3::Window, radius_points: f32) {
    if !shapes_windows() {
        return;
    }
    let Some((width, height)) = sdl3::video::window_size(sdl) else {
        return;
    };
    let radius = radius_points.ceil().max(0.0) as i32;
    let fresh = (width, height, radius);
    let unchanged =
        CORNER_SHAPES.with(|shapes| shapes.borrow().get(&(sdl as usize)) == Some(&fresh));
    if unchanged {
        return;
    }
    let bands = match radius > 0 {
        true => rounded_bands(width, height, radius_points),
        false => Vec::new(),
    };
    if sdl3::video::set_window_corner_shape(sdl, &bands) {
        CORNER_SHAPES.with(|shapes| {
            shapes.borrow_mut().insert(sdl as usize, fresh);
        });
    }
}

/// Tell the compositor which of a see-through window it may treat as
/// opaque: everything but its rounded corners.
///
/// SDL sets no opaque region on a window it made transparent, and every
/// titled window is made that way in case the guest draws its own titlebar,
/// so without this a square window would be blended for nothing and the
/// guest's own alpha would show through it.
fn sync_opaque_region(sdl: sdl3::Window, radius_points: f32) {
    if sdl3::video::window_flags(sdl) & sdl3::video::flags::TRANSPARENT == 0 {
        return;
    }
    let Some((width, height)) = sdl3::video::window_size(sdl) else {
        return;
    };
    let radius = radius_points.ceil().max(0.0) as i32;
    let fresh = (width, height, radius);
    let unchanged =
        OPAQUE_REGIONS.with(|regions| regions.borrow().get(&(sdl as usize)) == Some(&fresh));
    if unchanged {
        return;
    }
    let rect = |x, y, w, h| sdl3::Rect { x, y, w, h };
    let rects = match radius > 0 && width > 2 * radius && height > 2 * radius {
        true => vec![
            rect(0, radius, width, height - 2 * radius),
            rect(radius, 0, width - 2 * radius, radius),
            rect(radius, height - radius, width - 2 * radius, radius),
        ],
        false => vec![rect(0, 0, width, height)],
    };
    if sdl3::video::set_window_opaque_region(sdl, &rects) {
        OPAQUE_REGIONS.with(|regions| {
            regions.borrow_mut().insert(sdl as usize, fresh);
        });
    }
}

// The buttons a guest-drawn titlebar has none of.
//
// A full-size content view covers the whole window, so AppKit floats the
// window buttons over the guest's own titlebar. They are drawn into the
// window's own top rows rather than a window of this runtime's: a separate
// window would stack, minimize and animate on its own, and a child surface
// is not blended against its parent on X11.

fn control_icons() -> Option<Arc<Icons>> {
    static ICONS: OnceLock<Option<Arc<Icons>>> = OnceLock::new();
    ICONS
        .get_or_init(|| {
            let dir = std::path::PathBuf::from(std::env::var_os(CONTROL_ICONS_ENV)?);
            let load = |name: &str| {
                [".symbolic.png", ".png"].into_iter().find_map(|suffix| {
                    let bytes = std::fs::read(dir.join(format!("{name}{suffix}"))).ok()?;
                    let bitmap = crate::raster::decode(&bytes)?;
                    Some(chrome::Image {
                        width: bitmap.width as usize,
                        height: bitmap.height as usize,
                        pixels: bitmap.pixels,
                    })
                })
            };
            let icons = Icons {
                minimize: load("window-minimize-symbolic")?,
                maximize: load("window-maximize-symbolic")?,
                restore: load("window-restore-symbolic")?,
                close: load("window-close-symbolic")?,
            };
            Some(Arc::new(icons))
        })
        .clone()
}

/// One window's buttons, as last drawn.
struct Buttons {
    sdl: usize,
    /// What the pointer has done to them, as it happens.
    controls: Controls,
    /// What the rows now on the screen were painted from. The pointer moves
    /// `controls` on its own, so this is what a repaint is decided against.
    drawn: Controls,
    layout: ControlsLayout,
    /// The strip's size in pixels, and the window's in points.
    size: (u32, u32),
    points: (i32, i32),
    dark: bool,
    generation: u64,
}

thread_local! {
    static BUTTONS: RefCell<HashMap<usize, Buttons>> = RefCell::new(HashMap::new());
}

/// Whether a window gets buttons of this runtime's drawn over its content.
///
/// Only a main window: a panel, a child window and a full-screen window are
/// all ones AppKit leaves alone.
fn wants_buttons(facts: &Facts) -> bool {
    // A minimized window counts: the desktop animates what it last showed,
    // and tearing the rows down mid-animation squares its corners.
    facts.custom_titlebar
        && (facts.shown || facts.miniaturized)
        && !facts.panel
        && !facts.child
        && !facts.fullscreen
}

fn controls_for(facts: &Facts) -> Controls {
    Controls {
        closable: facts.closable,
        minimizable: facts.miniaturizable,
        zoomable: facts.resizable,
        maximized: facts.maximized,
        active: facts.key,
        hover: None,
        pressed: None,
        icons: control_icons(),
    }
}

/// The span `layout`'s buttons cover, in pixels, clamped to `width`.
fn band_of(layout: &ControlsLayout, scale: f32, width: u32) -> (u32, u32) {
    let mut left = f32::MAX;
    let mut right = f32::MIN;
    for (_, rect) in &layout.parts {
        left = left.min(rect.x);
        right = right.max(rect.right());
    }
    if left > right {
        return (0, 0);
    }
    let start = (left * scale).floor().max(0.0) as u32;
    let end = ((right * scale).ceil().max(0.0) as u32).min(width);
    (start.min(width), end.saturating_sub(start))
}

/// Bring every window's corners and buttons up to date, once per pump.
fn step_buttons() {
    let mut live = Vec::new();
    for window in crate::window::all() {
        let Some(facts) = crate::window::facts(window) else {
            continue;
        };
        let sdl = facts.sdl as sdl3::Window;
        // The guest draws the titlebar these sit on, so the desktop's theme
        // says nothing about what is behind them.
        let was = BUTTONS.with(|buttons| {
            buttons
                .borrow()
                .get(&(window as usize))
                .map(|existing| existing.dark)
        });
        let dark = backdrop_dark(sdl, was.unwrap_or_else(|| DARK.load(Ordering::Relaxed)));
        let theme = theme_for(dark);
        if !wants_buttons(&facts) {
            // Chrome of this runtime's carries its own corners and rows.
            if with_chromes(|chromes| !chromes.contains_key(&(window as usize))) {
                sync_opaque_region(sdl, 0.0);
                sync_corner_shape(sdl, 0.0);
            }
            continue;
        }
        // Nothing of a minimized window's is redrawn: what it last showed
        // is what the desktop animates.
        if facts.miniaturized {
            live.push(window as usize);
            continue;
        }
        let (Some((width, height)), Some((pixel_width, _))) = (
            sdl3::video::window_size(sdl),
            sdl3::video::window_size_in_pixels(sdl),
        ) else {
            continue;
        };
        let scale = match width > 0 {
            true => pixel_width as f32 / width as f32,
            false => 1.0,
        };
        // Wayland shows the alpha painted into the corners; X11 cuts them
        // out of the frame, which needs no alpha at all.
        let rounds = match shapes_windows() {
            true => can_round(sdl),
            false => rounds(sdl),
        };
        let radius_points = match rounds {
            true => theme.window_corner_radius,
            false => 0.0,
        };
        sync_opaque_region(sdl, radius_points);
        sync_corner_shape(sdl, radius_points);
        live.push(window as usize);
        let mut controls = controls_for(&facts);
        let strip_height = theme.titlebar_height;
        let size = (
            pixel_width.max(1) as u32,
            (strip_height * scale).round().max(1.0) as u32,
        );
        let painted = BUTTONS.with(|buttons| {
            let mut buttons = buttons.borrow_mut();
            let existing = buttons.get(&(window as usize));
            if let Some(existing) = existing {
                controls.hover = existing.controls.hover;
                controls.pressed = existing.controls.pressed;
                if existing.sdl == sdl as usize
                    && existing.drawn == controls
                    && existing.size == size
                    && existing.points == (width, height)
                    && existing.dark == dark
                {
                    return None;
                }
            }
            let layout = controls.layout(
                Rect::new(0.0, 0.0, width as f32, strip_height),
                theme,
            );
            let mut pixels = vec![0u8; size.0 as usize * size.1 as usize * 4];
            {
                let mut canvas = Canvas::new(
                    &mut pixels,
                    size.0 as usize,
                    size.1 as usize,
                    size.0 as usize * 4,
                    scale,
                );
                controls.paint(&mut canvas, &layout, theme);
            }
            let generation = existing.map_or(1, |existing| existing.generation + 1);
            let pixels = Arc::new(Pixels {
                width: size.0,
                height: size.1,
                pixels,
                generation,
                radius: match shapes_windows() {
                    true => 0.0,
                    false => radius_points * scale,
                },
                over_content: true,
                band: band_of(&layout, scale, size.0),
            });
            buttons.insert(
                window as usize,
                Buttons {
                    sdl: sdl as usize,
                    drawn: controls.clone(),
                    controls,
                    layout,
                    size,
                    points: (width, height),
                    dark,
                    generation,
                },
            );
            Some(pixels)
        });
        let Some(pixels) = painted else {
            continue;
        };
        PIXELS
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .get_or_insert_with(HashMap::new)
            .insert(sdl as usize, pixels);
        crate::backing::chrome_changed(sdl);
    }
    let gone: Vec<(usize, usize)> = BUTTONS.with(|buttons| {
        buttons
            .borrow()
            .iter()
            .filter(|(window, _)| !live.contains(window))
            .map(|(window, buttons)| (*window, buttons.sdl))
            .collect()
    });
    for (window, sdl) in gone {
        BUTTONS.with(|buttons| buttons.borrow_mut().remove(&window));
        forget_sdl(sdl as sdl3::Window);
    }
}

/// Which button is at `x`, `y` of a window, in its points.
fn locate_button(window: Id, x: f32, y: f32) -> Option<chrome::controls::Part> {
    BUTTONS.with(|buttons| {
        let buttons = buttons.borrow();
        let entry = buttons.get(&(window as usize))?;
        entry.controls.hit(&entry.layout, Point::new(x, y))
    })
}

/// Whether a window has buttons of this runtime's over its content.
fn has_buttons(window: Id) -> bool {
    BUTTONS.with(|buttons| buttons.borrow().contains_key(&(window as usize)))
}

/// Give a window's buttons a new hover or pressed button; true when it
/// changed and they have to be drawn again.
fn set_button_state(
    window: Id,
    hover: Option<chrome::controls::Part>,
    pressed: Option<Option<chrome::controls::Part>>,
) -> bool {
    BUTTONS.with(|buttons| {
        let mut buttons = buttons.borrow_mut();
        let Some(entry) = buttons.get_mut(&(window as usize)) else {
            return false;
        };
        let before = (entry.controls.hover, entry.controls.pressed);
        entry.controls.hover = hover;
        if let Some(pressed) = pressed {
            entry.controls.pressed = pressed;
        }
        before != (entry.controls.hover, entry.controls.pressed)
    })
}

/// Pointer motion over a window with buttons; true when they took it.
fn buttons_pointer_moved(window: Id, x: f32, y: f32) -> bool {
    if !has_buttons(window) {
        return false;
    }
    let at = locate_button(window, x, y);
    set_button_state(window, at, None);
    at.is_some()
}

/// A press or release over a window's buttons; true when they took it.
fn buttons_pointer_button(window: Id, button: u8, down: bool, x: f32, y: f32) -> bool {
    use chrome::controls::Part as Button;
    const LEFT: u8 = 1;
    if !has_buttons(window) || button != LEFT {
        return false;
    }
    let at = locate_button(window, x, y);
    let pressed = BUTTONS.with(|buttons| {
        buttons
            .borrow()
            .get(&(window as usize))
            .and_then(|entry| entry.controls.pressed)
    });
    set_button_state(window, at, Some(if down { at } else { None }));
    if down {
        return at.is_some();
    }
    // A click is a press and a release on the same button, as a Mac's is.
    let Some(pressed) = pressed.filter(|pressed| Some(*pressed) == at) else {
        return pressed.is_some();
    };
    match pressed {
        Button::Close => send(window, "performClose:"),
        Button::Minimize => send(window, "performMiniaturize:"),
        Button::Maximize => send(window, "performZoom:"),
    }
    true
}


// Menu tracking.

/// One open menu panel.
struct Level {
    /// The items shown, retained, in panel order.
    items: Vec<Id>,
    /// The menu each item was read from, for its delegate.
    menu: Id,
    panel: Panel,
    layout: PanelLayout,
    popup: sdl3::Window,
    popup_id: u32,
}

struct Tracking {
    window: Id,
    row: Row,
    /// The bar title the menus hang from.
    title: usize,
    levels: Vec<Level>,
    /// The panel the arrow keys move in: the one the pointer was last in,
    /// or the one the keyboard last entered.
    focus: usize,
    /// The pop-up button these menus belong to, which is told what was
    /// chosen; zero for the menu bar's.
    chooser: usize,
}

/// `title` for menus that hang from no bar title.
const NO_TITLE: usize = usize::MAX;

/// Pop `menu` up at `(x, y)` points from `window`'s top left, as a pop-up
/// button does; choosing an item is reported to `chooser` through
/// [`crate::popup::chose`].
pub(crate) fn pop_up(window: Id, menu: Id, x: f32, y: f32, chooser: Id) {
    close_menus();
    // SAFETY: a window this crate made.
    let parent = unsafe { crate::window::sdl_window(window) };
    let items = crate::menu::prepare(menu);
    let Some(level) = make_level(parent, x, y, menu, items) else {
        return;
    };
    TRACKING.with(|t| {
        *t.borrow_mut() = Some(Tracking {
            window,
            row: Row::Titlebar,
            title: NO_TITLE,
            levels: vec![level],
            focus: 0,
            chooser: chooser as usize,
        })
    });
}

thread_local! {
    static TRACKING: RefCell<Option<Tracking>> = const { RefCell::new(None) };
}

/// The innermost open menu's popup, for a script to drive.
pub(crate) fn menu_popup() -> Option<sdl3::Window> {
    TRACKING.with(|t| t.borrow().as_ref()?.levels.last().map(|level| level.popup))
}

fn tracking_window() -> Option<Id> {
    TRACKING.with(|t| t.borrow().as_ref().map(|t| t.window))
}

fn tracking_title() -> Option<(Row, usize)> {
    TRACKING.with(|t| t.borrow().as_ref().map(|t| (t.row, t.title)))
}

fn tracking_popup(id: u32) -> bool {
    TRACKING.with(|t| {
        t.borrow()
            .as_ref()
            .is_some_and(|t| t.levels.iter().any(|level| level.popup_id == id))
    })
}

/// Open the menu under a bar title, closing whichever was open.
fn open_menu(window: Id, row: Row, title: usize) {
    close_menus();
    let titles = menu_titles();
    let Some((item, _)) = titles.get(title) else {
        return;
    };
    let submenu = crate::menu::submenu_of(*item);
    if submenu.is_null() {
        return;
    }
    let Some(anchor) = part_rect(window, row, Part::Menu(title)) else {
        return;
    };
    let items = crate::menu::prepare(submenu);
    begin(window, row, title, anchor, submenu, items);
}

/// Open the chevron's panel: the bar titles that did not fit, each leading to
/// its menu.
fn open_overflow(window: Id, row: Row, first: usize) {
    close_menus();
    let main = crate::menu::main_menu();
    let Some(anchor) = part_rect(window, row, Part::Overflow(first)) else {
        return;
    };
    let items: Vec<Id> = crate::menu::shown_items(main)
        .into_iter()
        .skip(first)
        .collect();
    begin(window, row, first, anchor, main, items);
}

fn begin(window: Id, row: Row, title: usize, anchor: Rect, menu: Id, items: Vec<Id>) {
    // SAFETY: a window this crate made.
    let parent = unsafe { crate::window::sdl_window(window) };
    let Some(level) = make_level(parent, anchor.x, anchor.bottom(), menu, items) else {
        return;
    };
    TRACKING.with(|t| {
        *t.borrow_mut() = Some(Tracking {
            window,
            row,
            title,
            levels: vec![level],
            focus: 0,
            chooser: 0,
        })
    });
}

/// Build a panel for `items` and show it in a popup of `parent` at the given
/// offset.
fn make_level(parent: sdl3::Window, x: f32, y: f32, menu: Id, items: Vec<Id>) -> Option<Level> {
    if parent.is_null() {
        crate::menu::release_items(items);
        return None;
    }
    let panel = Panel {
        items: items.iter().map(|item| panel_item(*item)).collect(),
        highlighted: None,
    };
    let theme = theme();
    let layout = panel.layout(Rect::new(0.0, 0.0, 0.0, 0.0), theme);
    let flags = sdl3::video::flags::POPUP_MENU | sdl3::video::flags::HIGH_PIXEL_DENSITY;
    let Some(popup) = sdl3::video::create_popup_window(
        parent,
        x.round() as i32,
        y.round() as i32,
        layout.bounds.width.ceil() as i32,
        layout.bounds.height.ceil() as i32,
        flags,
    ) else {
        crate::window::trace(format_args!(
            "a menu's popup could not be made: {}",
            sdl3::error()
        ));
        crate::menu::release_items(items);
        return None;
    };
    crate::menu::will_open(menu);
    let level = Level {
        items,
        menu,
        panel,
        layout,
        popup,
        popup_id: sdl3::video::window_id(popup),
    };
    paint_level(&level);
    Some(level)
}

fn panel_item(item: Id) -> Item {
    if crate::menu::is_separator(item) {
        return Item::separator();
    }
    let submenu = !crate::menu::submenu_of(item).is_null();
    // Validation first: a validator may retitle the item, as a window does
    // "Enter Full Screen".
    let enabled = crate::menu::is_item_enabled(item);
    Item {
        title: crate::menu::display_title(item),
        shortcut: crate::menu::shortcut_label(item),
        enabled,
        state: match crate::menu::state_of(item) {
            1 => chrome::menu::State::On,
            -1 => chrome::menu::State::Mixed,
            _ => chrome::menu::State::Off,
        },
        submenu,
        separator: false,
        indent: crate::menu::indentation(item).min(15) as u8,
    }
}

fn paint_level(level: &Level) {
    let theme = theme();
    let Some((width, _)) = sdl3::video::window_size(level.popup) else {
        return;
    };
    sdl3::video::present_window(level.popup, |surface| {
        let scale = match width > 0 {
            true => surface.width as f32 / width as f32,
            false => 1.0,
        };
        let length = surface.pitch as usize * surface.height as usize;
        // SAFETY: SDL reported `pitch` bytes per row for `height` rows, and
        // the surface is locked for the duration of this call.
        let pixels = unsafe { std::slice::from_raw_parts_mut(surface.pixels, length) };
        let mut canvas = Canvas::new(
            pixels,
            surface.width as usize,
            surface.height as usize,
            surface.pitch as usize,
            scale,
        );
        level.panel.paint(&mut canvas, &level.layout, theme);
        dump_popup("menu", level.popup_id, surface, pixels);
        true
    });
}

/// Repaint the open menus, after the theme changed under them.
fn repaint_menus() {
    TRACKING.with(|tracking| {
        if let Some(tracking) = tracking.borrow().as_ref() {
            tracking.levels.iter().for_each(paint_level);
        }
    });
}

/// `ROSEMARY_STORE_OUT=DIR` writes each menu panel and full-screen reveal as
/// it is painted, beside the window stores, for a session with no screen to
/// look at.
fn dump_popup(kind: &str, id: u32, surface: &sdl3::video::Presentation, pixels: &[u8]) {
    let Some(directory) = std::env::var_os("ROSEMARY_STORE_OUT") else {
        return;
    };
    let (width, height) = (surface.width as usize, surface.height as usize);
    let mut out = format!("P6\n{width} {height}\n255\n").into_bytes();
    for row in 0..height {
        let start = row * surface.pitch as usize;
        for texel in pixels[start..start + width * 4].as_chunks::<4>().0 {
            out.extend_from_slice(&[texel[2], texel[1], texel[0]]);
        }
    }
    let _ = std::fs::write(
        std::path::Path::new(&directory).join(format!("{kind}-{id}.ppm")),
        out,
    );
}

/// Tear down every open panel, telling each menu's delegate.
pub(crate) fn close_menus() {
    let Some(tracking) = TRACKING.with(|t| t.borrow_mut().take()) else {
        return;
    };
    for level in tracking.levels.into_iter().rev() {
        close_level(level);
    }
}

fn close_level(level: Level) {
    sdl3::video::destroy_window(level.popup);
    crate::menu::did_close(level.menu);
    crate::menu::release_items(level.items);
}

/// Close every panel deeper than `depth`.
fn truncate_levels(depth: usize) {
    let closed: Vec<Level> = TRACKING.with(|t| {
        t.borrow_mut()
            .as_mut()
            .map(|t| {
                t.focus = t.focus.min(depth.saturating_sub(1));
                t.levels.split_off(depth.min(t.levels.len()))
            })
            .unwrap_or_default()
    });
    for level in closed.into_iter().rev() {
        close_level(level);
    }
}

/// Change the highlighted row of the panel at `depth`, and open or close the
/// submenu that goes with it.
fn highlight(depth: usize, row: Option<usize>) {
    let changed = TRACKING.with(|t| {
        let mut t = t.borrow_mut();
        let level = t.as_mut()?.levels.get_mut(depth)?;
        if level.panel.highlighted == row {
            return Some(false);
        }
        level.panel.highlighted = row;
        paint_level(level);
        Some(true)
    });
    if changed != Some(true) {
        return;
    }
    truncate_levels(depth + 1);
    let Some(row) = row else {
        return;
    };
    // The highlighted row's submenu opens beside it.
    let child = TRACKING.with(|t| {
        let t = t.borrow();
        let level = t.as_ref()?.levels.get(depth)?;
        let item = *level.items.get(row)?;
        let submenu = crate::menu::submenu_of(item);
        (!submenu.is_null() && level.panel.selectable(row)).then(|| {
            let rect = level.layout.rows[row];
            let theme = theme();
            (
                level.popup,
                level.layout.bounds.width - 4.0,
                rect.y - theme.panel_padding,
                submenu,
            )
        })
    });
    let Some((parent, x, y, submenu)) = child else {
        return;
    };
    let items = crate::menu::prepare(submenu);
    if let Some(level) = make_level(parent, x, y, submenu, items) {
        TRACKING.with(|t| {
            if let Some(t) = t.borrow_mut().as_mut() {
                t.levels.push(level);
            }
        });
    }
}

fn level_of_popup(id: u32) -> Option<usize> {
    TRACKING.with(|t| {
        t.borrow()
            .as_ref()?
            .levels
            .iter()
            .position(|level| level.popup_id == id)
    })
}

fn row_at(depth: usize, x: f32, y: f32) -> Option<usize> {
    TRACKING.with(|t| {
        let t = t.borrow();
        let level = t.as_ref()?.levels.get(depth)?;
        level.panel.hit(&level.layout, Point::new(x, y))
    })
}

fn tracking_motion(id: u32, x: f32, y: f32) {
    let Some(depth) = level_of_popup(id) else {
        return;
    };
    TRACKING.with(|t| {
        if let Some(t) = t.borrow_mut().as_mut() {
            t.focus = depth;
        }
    });
    let row = row_at(depth, x, y);
    // Leaving a panel for its submenu keeps the row that opened it lit.
    if row.is_none()
        && depth + 1 < TRACKING.with(|t| t.borrow().as_ref().map_or(0, |t| t.levels.len()))
    {
        return;
    }
    highlight(depth, row);
}

fn tracking_release(id: u32, x: f32, y: f32) {
    let Some(depth) = level_of_popup(id) else {
        return;
    };
    if let Some(row) = row_at(depth, x, y) {
        choose(depth, row);
    }
}

/// Choose the item at `row` of the panel at `depth`, if it can be chosen.
fn choose(depth: usize, row: usize) {
    let chosen = TRACKING.with(|t| {
        let t = t.borrow();
        let t = t.as_ref()?;
        let level = t.levels.get(depth)?;
        let item = *level.items.get(row)?;
        (level.panel.selectable(row) && crate::menu::submenu_of(item).is_null())
            .then(|| (objc::arc::retain(item), objc::arc::retain(t.chooser as Id)))
    });
    let Some((item, chooser)) = chosen else {
        return;
    };
    // Closed before the action runs: an action may run a modal loop, which
    // pumps events, and the menu must not be open underneath it.
    close_menus();
    match chooser.is_null() {
        true => crate::menu::perform(item),
        false => crate::popup::chose(chooser, item),
    }
    objc::arc::release(chooser);
    objc::arc::release(item);
}

fn choose_highlighted() {
    let highlighted = TRACKING.with(|t| {
        let t = t.borrow();
        let t = t.as_ref()?;
        Some((t.focus, t.levels.get(t.focus)?.panel.highlighted?))
    });
    if let Some((depth, row)) = highlighted {
        choose(depth, row);
    }
}

/// Move the focused panel's highlight by one row that can be highlighted.
fn move_highlight(step: isize) {
    let target = TRACKING.with(|t| {
        let t = t.borrow();
        let t = t.as_ref()?;
        let panel = &t.levels.get(t.focus)?.panel;
        let count = panel.items.len() as isize;
        if count == 0 {
            return None;
        }
        let start = panel
            .highlighted
            .map_or(if step > 0 { -1 } else { count }, |at| at as isize);
        (1..=count)
            .map(|n| (start + step * n).rem_euclid(count) as usize)
            .find(|at| panel.selectable(*at) || panel.items[*at].submenu)
            .map(|at| (t.focus, at))
    });
    if let Some((depth, row)) = target {
        highlight(depth, Some(row));
    }
}

/// Right arrow: into the open submenu, or on to the next bar title.
fn enter_or_next(step: isize) {
    let child = TRACKING.with(|t| {
        let mut t = t.borrow_mut();
        let t = t.as_mut()?;
        (t.focus + 1 < t.levels.len()).then(|| {
            t.focus += 1;
            t.focus
        })
    });
    match child {
        Some(depth) => highlight_first(depth),
        None => next_title(step),
    }
}

/// Left arrow: out of a submenu, or back to the previous bar title.
fn leave_or_next(step: isize) {
    let focus = TRACKING.with(|t| t.borrow().as_ref().map_or(0, |t| t.focus));
    match focus > 0 {
        true => truncate_levels(focus),
        false => next_title(step),
    }
}

fn highlight_first(depth: usize) {
    let row = TRACKING.with(|t| {
        let t = t.borrow();
        let panel = &t.as_ref()?.levels.get(depth)?.panel;
        (0..panel.items.len()).find(|at| panel.selectable(*at) || panel.items[*at].submenu)
    });
    if row.is_some() {
        highlight(depth, row);
    }
}

/// Open the bar title `step` along from the open one.
fn next_title(step: isize) {
    let Some((window, (row, title))) = tracking_window().zip(tracking_title()) else {
        return;
    };
    if title == NO_TITLE {
        return;
    }
    let count = with_chromes(|chromes| {
        let chrome = chromes.get(&(window as usize))?;
        let layout = match row {
            Row::Titlebar => &chrome.titlebar_layout,
            Row::Strip => &chrome.strip_layout,
        };
        Some(
            layout
                .parts
                .iter()
                .filter(|(part, _)| matches!(part, Part::Menu(_)))
                .count(),
        )
    });
    let Some(count) = count.filter(|count| *count > 0) else {
        return;
    };
    let next = (title as isize + step).rem_euclid(count as isize) as usize;
    open_menu(window, row, next);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reassigning_the_main_menu_preserves_tracking_until_the_menu_changes() {
        crate::bootstrap();
        let app_class = objc::class::lookup(c"NSApplication").expect("NSApplication");
        let menu_class = objc::class::lookup(c"NSMenu").expect("NSMenu");
        let app = objc::object::create_instance(app_class, 0);
        let first = objc::object::create_instance(menu_class, 0);
        let second = objc::object::create_instance(menu_class, 0);
        let selector = objc::sel::get("setMainMenu:");
        // SAFETY: -setMainMenu: is void (id, SEL, id) on NSApplication
        let set_main_menu: unsafe extern "C" fn(Id, objc::sel::Sel, Id) =
            unsafe { std::mem::transmute(objc::msg::entry()) };
        // SAFETY: The receiver is an application and both menus are live
        unsafe {
            set_main_menu(app, selector, first);
            // An empty tracking session observes teardown without an SDL surface
            TRACKING.with(|tracking| {
                assert!(tracking.borrow().is_none());
                *tracking.borrow_mut() = Some(Tracking {
                    window: std::ptr::null_mut(),
                    row: Row::Titlebar,
                    title: NO_TITLE,
                    levels: Vec::new(),
                    focus: 0,
                    chooser: 0,
                });
            });
            set_main_menu(app, selector, first);
            assert!(
                TRACKING.with(|tracking| tracking.borrow().is_some()),
                "reassigning the same menu must preserve tracking"
            );
            set_main_menu(app, selector, second);
            assert!(
                TRACKING.with(|tracking| tracking.borrow().is_none()),
                "replacing the menu must end tracking"
            );
            set_main_menu(app, selector, std::ptr::null_mut());
        }
        objc::arc::release(first);
        objc::arc::release(second);
        objc::arc::release(app);
    }

    #[test]
    fn the_desktop_draws_the_window_unless_this_is_a_mac() {
        let config = Config::parse(None, None);
        match cfg!(target_os = "macos") {
            true => {
                assert_eq!(config.decorations, Decorations::Client);
                assert_eq!(config.menu, MenuPlacement::Titlebar);
            }
            false => {
                assert_eq!(config.decorations, Decorations::Server);
                assert_eq!(config.menu, MenuPlacement::Hidden);
            }
        }
        let asked = Config::parse(Some("client"), None);
        assert_eq!(asked.decorations, Decorations::Client);
        assert_eq!(asked.menu, MenuPlacement::Titlebar);
    }

    #[test]
    fn server_decorations_show_no_menus_until_asked() {
        let config = Config::parse(Some("server"), None);
        assert_eq!(config.menu, MenuPlacement::Hidden);
        // The titlebar is the host's, so there is nowhere else to put them.
        let config = Config::parse(Some("server"), Some("titlebar"));
        assert_eq!(config.menu, MenuPlacement::Strip);
        let config = Config::parse(Some("server"), Some("strip"));
        assert_eq!(config.menu, MenuPlacement::Strip);
        let config = Config::parse(Some("Server"), Some("none"));
        assert_eq!(config.menu, MenuPlacement::Hidden);
    }

    #[test]
    fn an_unknown_value_is_the_default() {
        let config = Config::parse(Some("sideways"), Some("everywhere"));
        assert_eq!(config, Config::parse(None, None));
    }

    #[test]
    fn the_inset_is_the_rows_a_window_draws() {
        let theme = theme();
        let client = Config::parse(Some("client"), None);
        let titlebar = f64::from(theme.titlebar_height);
        let panel_titlebar = f64::from(theme.panel_titlebar_height);
        let strip = f64::from(theme.strip_height);
        assert_eq!(inset_for(client, true, false, false), titlebar);
        assert_eq!(inset_for(client, false, false, false), 0.0);
        assert_eq!(inset_for(client, true, false, true), 0.0, "full screen");

        let client_strip = Config::parse(Some("client"), Some("strip"));
        assert_eq!(
            inset_for(client_strip, true, false, false),
            titlebar + strip
        );
        // A panel has no menu bar of its own, and a shorter titlebar.
        assert_eq!(inset_for(client_strip, true, true, false), panel_titlebar);

        let server = Config::parse(Some("server"), Some("strip"));
        assert_eq!(inset_for(server, true, false, false), strip);
        assert_eq!(inset_for(server, true, true, false), 0.0);
        let server_bare = Config::parse(Some("server"), Some("none"));
        assert_eq!(inset_for(server_bare, true, false, false), 0.0);
    }

    /// The reveal slides in and out over `REVEAL_SECONDS`, may turn back
    /// part of the way, and shows at least a row while it moves.
    #[test]
    fn the_full_screen_reveal_slides_in_and_out() {
        let quarter = REVEAL_SECONDS / 4.0;
        let mut progress = 0.0;
        for _ in 0..2 {
            progress = advance(progress, true, quarter);
        }
        assert_eq!(progress, 0.5);
        assert_eq!(visible_height(progress, 28.0), 14);
        progress = advance(progress, false, quarter);
        assert_eq!(progress, 0.25);
        assert_eq!(advance(progress, false, REVEAL_SECONDS), 0.0);
        assert_eq!(advance(progress, true, REVEAL_SECONDS * 2.0), 1.0);

        assert_eq!(visible_height(0.01, 28.0), 1, "a sliver while moving");
        assert_eq!(visible_height(1.0, 28.0), 28);
        // Eased: slow to start, so less than a linear slide.
        assert!(visible_height(0.25, 28.0) < 7);
    }

    #[test]
    fn the_hit_test_drags_from_the_titlebar_and_resizes_from_the_edges() {
        use sdl3::video::HitTestResult as R;
        let key = 0x5eed_usize;
        HIT_MAPS
            .lock()
            .unwrap()
            .get_or_insert_with(HashMap::new)
            .insert(
                key,
                HitMap {
                    width: 400.0,
                    height: 300.0,
                    drag_bottom: 28.0,
                    controls: vec![Rect::new(8.0, 8.0, 12.0, 12.0)],
                    resizable: true,
                    surface: 0,
                },
            );
        let at = |x, y| {
            let point = sdl3::video::Point { x, y };
            // SAFETY: a live point; the window is only used as a key and to
            // read flags, which SDL answers as zero for one it does not know.
            unsafe { hit_test(key as sdl3::Window, &point, std::ptr::null_mut()) }
        };
        assert_eq!(at(200, 14), R::Draggable);
        assert_eq!(at(12, 12), R::Normal, "a window button is a control");
        assert_eq!(at(200, 100), R::Normal, "the content is the guest's");
        assert_eq!(at(0, 150), R::ResizeLeft);
        assert_eq!(at(399, 299), R::ResizeBottomRight);
        assert_eq!(at(200, 1), R::ResizeTop);
        HIT_MAPS.lock().unwrap().as_mut().unwrap().remove(&key);
    }

    fn custom_titlebar_facts() -> Facts {
        Facts {
            titled: false,
            closable: true,
            miniaturizable: true,
            resizable: true,
            shown: true,
            custom_titlebar: true,
            ..Facts::default()
        }
    }

    #[test]
    fn the_bands_a_frame_is_cut_to_are_a_rounded_rectangle() {
        let (width, height) = (400, 300);
        let bands = rounded_bands(width, height, 10.0);
        assert!(bands.len() > 3, "a corner needs a row each");
        assert!(
            bands.iter().all(|band| band.x >= 0
                && band.y >= 0
                && band.x + band.w <= width
                && band.y + band.h <= height),
            "no band leaves the window"
        );
        let first = bands.first().expect("a first row");
        assert!(first.x > 0, "the top row is cut in from the left");
        assert_eq!(first.x + first.w, width - first.x, "and by as much right");
        let middle = bands
            .iter()
            .find(|band| band.h > 1)
            .expect("a band between the corners");
        assert_eq!((middle.x, middle.w), (0, width), "the middle is full width");
        let bottom = bands
            .iter()
            .find(|band| band.y == height - 1)
            .expect("a bottom row");
        assert_eq!(
            (bottom.x, bottom.w),
            (first.x, first.w),
            "the bottom corners match the top"
        );

        let square = rounded_bands(width, height, 0.0);
        assert_eq!(square.len(), 1, "a square window is one band");
        assert_eq!((square[0].w, square[0].h), (width, height));
    }

    #[test]
    fn hovering_a_button_leaves_the_rows_needing_a_repaint() {
        use chrome::controls::Part as Button;
        let window = 0x5eef_usize as Id;
        let controls = controls_for(&custom_titlebar_facts());
        let theme = Theme::light();
        BUTTONS.with(|buttons| {
            buttons.borrow_mut().insert(
                window as usize,
                Buttons {
                    sdl: 1,
                    drawn: controls.clone(),
                    layout: controls.layout(Rect::new(0.0, 0.0, 400.0, 32.0), &theme),
                    controls,
                    size: (400, 32),
                    points: (400, 300),
                    dark: false,
                    generation: 1,
                },
            );
        });
        assert!(set_button_state(window, Some(Button::Close), None));
        BUTTONS.with(|buttons| {
            let buttons = buttons.borrow();
            let entry = buttons.get(&(window as usize)).expect("the entry");
            assert_ne!(
                entry.controls, entry.drawn,
                "the pump has to see the hover as a change"
            );
        });
        BUTTONS.with(|buttons| buttons.borrow_mut().remove(&(window as usize)));
    }

    #[test]
    fn a_minimized_window_keeps_its_buttons_for_the_animation() {
        let mut facts = custom_titlebar_facts();
        facts.shown = false;
        facts.miniaturized = true;
        assert!(wants_buttons(&facts));
    }

    #[test]
    fn the_band_spans_the_buttons_in_pixels() {
        use chrome::controls::{ControlsLayout, Part};
        let layout = ControlsLayout {
            bounds: Rect::new(0.0, 0.0, 500.0, 32.0),
            parts: vec![
                (Part::Minimize, Rect::new(412.0, 0.0, 28.0, 32.0)),
                (Part::Maximize, Rect::new(440.0, 0.0, 28.0, 32.0)),
                (Part::Close, Rect::new(468.0, 0.0, 28.0, 32.0)),
            ],
        };
        assert_eq!(band_of(&layout, 1.0, 500), (412, 84));
        assert_eq!(band_of(&layout, 2.0, 1000), (824, 168));
        // Never past the rows that were painted.
        assert_eq!(band_of(&layout, 2.0, 900), (824, 76));
        let empty = ControlsLayout {
            bounds: Rect::new(0.0, 0.0, 500.0, 32.0),
            parts: Vec::new(),
        };
        assert_eq!(band_of(&empty, 1.0, 500), (0, 0));
    }

    #[test]
    fn the_ink_follows_the_frame_and_only_flips_past_a_margin() {
        let key = 0x9ab0 as sdl3::Window;
        forget_backdrop(key);
        // Nothing sampled yet: the desktop's theme is all there is to go on.
        assert_eq!(backdrop_dark(key, false), DARK.load(Ordering::Relaxed));
        note_backdrop(key, 0.9);
        assert!(!backdrop_dark(key, true), "a white page wants dark ink");
        note_backdrop(key, 0.02);
        assert!(backdrop_dark(key, false), "a black page wants light ink");
        // Inside the margin, whatever was drawn last holds rather than flickering.
        note_backdrop(key, 0.18);
        assert!(backdrop_dark(key, true));
        assert!(!backdrop_dark(key, false));
        forget_backdrop(key);
        assert_eq!(backdrop_dark(key, false), DARK.load(Ordering::Relaxed));
    }

    #[test]
    fn only_a_main_window_with_its_own_titlebar_gets_buttons() {
        assert!(wants_buttons(&custom_titlebar_facts()));
        let without = |change: fn(&mut Facts)| {
            let mut facts = custom_titlebar_facts();
            change(&mut facts);
            wants_buttons(&facts)
        };
        assert!(!without(|f| f.custom_titlebar = false), "a plain titlebar");
        assert!(!without(|f| f.panel = true), "a utility panel");
        assert!(!without(|f| f.child = true), "a child window");
        assert!(!without(|f| f.fullscreen = true), "full screen");
        assert!(!without(|f| f.shown = false), "a hidden window");
    }

    #[test]
    fn the_buttons_follow_what_the_window_can_do() {
        let mut facts = custom_titlebar_facts();
        facts.miniaturizable = false;
        let controls = controls_for(&facts);
        assert!(controls.closable && controls.zoomable && !controls.minimizable);
        assert!(controls.any());

        facts.closable = false;
        facts.resizable = false;
        let controls = controls_for(&facts);
        assert!(!controls.any(), "a window with no buttons shows none");
    }

    #[test]
    fn a_windows_corners_come_from_the_rows_it_last_painted() {
        let key = 0x5ead_usize;
        assert_eq!(
            corner_radius(key as sdl3::Window),
            0.0,
            "a window with nothing painted is square"
        );
        PIXELS
            .lock()
            .unwrap()
            .get_or_insert_with(HashMap::new)
            .insert(
                key,
                Arc::new(Pixels {
                    width: 1,
                    height: 1,
                    pixels: vec![0; 4],
                    generation: 1,
                    radius: 12.0,
                    over_content: true,
                    band: (0, 0),
                }),
            );
        assert_eq!(corner_radius(key as sdl3::Window), 12.0);
        PIXELS.lock().unwrap().as_mut().unwrap().remove(&key);
        assert_eq!(corner_radius(key as sdl3::Window), 0.0);
    }
}
