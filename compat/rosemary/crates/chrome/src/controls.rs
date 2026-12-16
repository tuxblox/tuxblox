use crate::geometry::{Point, Rect};
use crate::paint::{Canvas, Color, Image};
use crate::theme::Theme;
use crate::titlebar::{self, Lights};
use crate::view::View;

/// Something in a control strip a click can land on.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Part {
    Minimize,
    Maximize,
    Close,
}

/// Which edge of the window the controls sit at.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Side {
    Leading,
    Trailing,
}

/// The desktop's own window-control glyphs, as alpha masks.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Icons {
    pub minimize: Image,
    pub maximize: Image,
    pub restore: Image,
    pub close: Image,
}

/// The square a desktop control is drawn and hit in.
const BUTTON: f32 = 28.0;
/// The glyph inside that square.
const GLYPH: f32 = 16.0;
/// Space between the strip and the window's edge.
const EDGE: f32 = 4.0;
/// The circle lit under the pointer, across.
const PLATE: f32 = 24.0;

/// The window buttons drawn over a guest-drawn titlebar.
#[derive(Clone, Debug, Default)]
pub struct Controls {
    pub closable: bool,
    pub minimizable: bool,
    pub zoomable: bool,
    /// Picks the restore glyph over the maximize one.
    pub maximized: bool,
    /// Whether the window is the key window.
    pub active: bool,
    pub hover: Option<Part>,
    pub pressed: Option<Part>,
    /// The desktop's icons, or `None` for a Mac's lights.
    pub icons: Option<std::sync::Arc<Icons>>,
}

/// Compared every frame, so the icons go by identity: they are loaded once
/// and never change, and the bitmaps are far too large to compare.
impl PartialEq for Controls {
    fn eq(&self, other: &Self) -> bool {
        let same_icons = match (&self.icons, &other.icons) {
            (Some(ours), Some(theirs)) => std::sync::Arc::ptr_eq(ours, theirs),
            (None, None) => true,
            _ => false,
        };
        same_icons
            && self.closable == other.closable
            && self.minimizable == other.minimizable
            && self.zoomable == other.zoomable
            && self.maximized == other.maximized
            && self.active == other.active
            && self.hover == other.hover
            && self.pressed == other.pressed
    }
}

#[derive(Clone, Debug, Default, PartialEq)]
pub struct ControlsLayout {
    pub bounds: Rect,
    pub parts: Vec<(Part, Rect)>,
}

impl ControlsLayout {
    pub fn rect_of(&self, part: Part) -> Option<Rect> {
        self.parts
            .iter()
            .find(|(candidate, _)| *candidate == part)
            .map(|(_, rect)| *rect)
    }
}

impl Controls {
    /// Whether there is any button to draw at all.
    pub fn any(&self) -> bool {
        self.closable || self.minimizable || self.zoomable
    }

    pub fn side(&self) -> Side {
        match self.icons.is_some() {
            true => Side::Trailing,
            false => Side::Leading,
        }
    }

    /// The strip's size in points.
    pub fn size(&self, theme: &Theme) -> (f32, f32) {
        let height = theme.titlebar_height;
        let width = match &self.icons {
            Some(_) => EDGE + self.shown().count() as f32 * BUTTON,
            None => theme.light_inset * 2.0 + 2.0 * theme.light_pitch,
        };
        (width, height)
    }

    /// The buttons this window has, in the order they are drawn.
    fn shown(&self) -> impl Iterator<Item = Part> + '_ {
        [
            (Part::Minimize, self.minimizable),
            (Part::Maximize, self.zoomable),
            (Part::Close, self.closable),
        ]
        .into_iter()
        .filter_map(|(part, has)| has.then_some(part))
    }

    fn lights(&self) -> Lights {
        Lights {
            closable: self.closable,
            minimizable: self.minimizable,
            zoomable: self.zoomable,
        }
    }

    fn glyph(&self, part: Part) -> Option<&Image> {
        let icons = self.icons.as_ref()?;
        Some(match part {
            Part::Minimize => &icons.minimize,
            Part::Maximize => match self.maximized {
                true => &icons.restore,
                false => &icons.maximize,
            },
            Part::Close => &icons.close,
        })
    }

    fn paint_button(&self, canvas: &mut Canvas, part: Part, rect: Rect, theme: &Theme) {
        let hovered = self.hover == Some(part);
        let pressed = self.pressed == Some(part);
        if hovered || pressed {
            let fill = match (part, theme.dark) {
                (Part::Close, _) => Color::rgb(0xE9, 0x3D, 0x3D),
                (_, true) => Color::rgba(0xFF, 0xFF, 0xFF, 0.16),
                (_, false) => Color::rgba(0, 0, 0, 0.11),
            };
            let fill = match pressed {
                true => fill.mix(Color::rgb(0, 0, 0), 0.2),
                false => fill,
            };
            canvas.fill_circle(rect.center(), PLATE / 2.0, fill);
        }
        let Some(glyph) = self.glyph(part) else {
            return;
        };
        let tint = match (part, hovered || pressed, self.active) {
            (Part::Close, true, _) => Color::rgb(0xFF, 0xFF, 0xFF),
            (_, _, true) => theme.title,
            (_, _, false) => theme.title_inactive,
        };
        let center = rect.center();
        let box_ = Rect::new(
            (center.x - GLYPH / 2.0).round(),
            (center.y - GLYPH / 2.0).round(),
            GLYPH,
            GLYPH,
        );
        canvas.draw_mask(glyph, box_, tint);
    }
}

impl View for Controls {
    type Part = Part;
    type Layout = ControlsLayout;

    fn layout(&self, bounds: Rect, theme: &Theme) -> ControlsLayout {
        let mut parts = Vec::new();
        match self.icons.is_some() {
            true => {
                let mut x = bounds.right() - EDGE - self.shown().count() as f32 * BUTTON;
                for part in self.shown() {
                    parts.push((part, Rect::new(x, bounds.y, BUTTON, bounds.height)));
                    x += BUTTON;
                }
            }
            false => {
                let radius = theme.light_diameter / 2.0;
                let reach = (radius + 3.0).min(theme.light_pitch / 2.0);
                for (at, part) in [Part::Close, Part::Minimize, Part::Maximize]
                    .into_iter()
                    .enumerate()
                {
                    let center = Point::new(
                        bounds.x + theme.light_inset + at as f32 * theme.light_pitch,
                        bounds.center().y,
                    );
                    parts.push((
                        part,
                        Rect::new(center.x - reach, center.y - reach, reach * 2.0, reach * 2.0),
                    ));
                }
            }
        }
        ControlsLayout { bounds, parts }
    }

    fn paint(&self, canvas: &mut Canvas, layout: &ControlsLayout, theme: &Theme) {
        if self.icons.is_some() {
            for (part, rect) in &layout.parts {
                self.paint_button(canvas, *part, *rect, theme);
            }
            return;
        }
        let lights = self.lights();
        let group_hovered = self.hover.is_some();
        for (part, rect) in &layout.parts {
            let light = match part {
                Part::Close => titlebar::Part::Close,
                Part::Minimize => titlebar::Part::Minimize,
                Part::Maximize => titlebar::Part::Zoom,
            };
            titlebar::paint_light(
                canvas,
                light,
                *rect,
                theme,
                titlebar::LightState {
                    lights,
                    active: self.active,
                    group_hovered,
                    pressed: self.pressed == Some(*part),
                },
            );
        }
    }

    fn hit(&self, layout: &ControlsLayout, point: Point) -> Option<Part> {
        layout
            .parts
            .iter()
            .find(|(part, rect)| rect.contains(point) && self.enabled(*part))
            .map(|(part, _)| *part)
    }
}

impl Controls {
    fn enabled(&self, part: Part) -> bool {
        match part {
            Part::Minimize => self.minimizable,
            Part::Maximize => self.zoomable,
            Part::Close => self.closable,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn icons() -> std::sync::Arc<Icons> {
        let mask = Image {
            width: 2,
            height: 2,
            pixels: [[0, 0, 0, 255]; 4].concat(),
        };
        std::sync::Arc::new(Icons {
            minimize: mask.clone(),
            maximize: mask.clone(),
            restore: mask.clone(),
            close: mask,
        })
    }

    fn controls() -> Controls {
        Controls {
            closable: true,
            minimizable: true,
            zoomable: true,
            active: true,
            ..Controls::default()
        }
    }

    #[test]
    fn the_desktops_buttons_end_at_the_trailing_edge_in_order() {
        let theme = Theme::light();
        let controls = Controls {
            icons: Some(icons()),
            ..controls()
        };
        assert_eq!(controls.side(), Side::Trailing);
        let (width, height) = controls.size(&theme);
        let layout = controls.layout(Rect::new(0.0, 0.0, width, height), &theme);
        let rect = |part| layout.rect_of(part).expect("a button");
        assert!(rect(Part::Minimize).x < rect(Part::Maximize).x);
        assert!(rect(Part::Maximize).x < rect(Part::Close).x);
        assert!(rect(Part::Close).right() <= width);
        assert!(width - rect(Part::Close).right() <= EDGE);
    }

    #[test]
    fn without_the_desktops_icons_the_lights_lead_as_a_mac_places_them() {
        let theme = Theme::light();
        let controls = controls();
        assert_eq!(controls.side(), Side::Leading);
        let (width, height) = controls.size(&theme);
        let layout = controls.layout(Rect::new(0.0, 0.0, width, height), &theme);
        let close = layout.rect_of(Part::Close).expect("a close light");
        assert!(close.center().x < width / 2.0);
        assert_eq!(
            controls.hit(&layout, close.center()),
            Some(Part::Close),
            "a light is hit where it is drawn"
        );
    }

    #[test]
    fn a_button_the_window_does_not_have_is_neither_laid_out_nor_hit() {
        let theme = Theme::light();
        let controls = Controls {
            minimizable: false,
            icons: Some(icons()),
            ..controls()
        };
        let (width, height) = controls.size(&theme);
        let layout = controls.layout(Rect::new(0.0, 0.0, width, height), &theme);
        assert!(layout.rect_of(Part::Minimize).is_none());
        assert_eq!(layout.parts.len(), 2);
    }

    #[test]
    fn the_button_under_the_pointer_is_lit_in_a_circle() {
        let theme = Theme::light();
        let controls = Controls {
            icons: Some(icons()),
            hover: Some(Part::Close),
            ..controls()
        };
        let (width, height) = controls.size(&theme);
        let (columns, rows) = (width as usize, height as usize);
        let mut pixels = vec![0u8; columns * rows * 4];
        let mut canvas = Canvas::new(&mut pixels, columns, rows, columns * 4, 1.0);
        let layout = controls.layout(Rect::new(0.0, 0.0, width, height), &theme);
        controls.paint(&mut canvas, &layout, &theme);
        let at = |x: f32, y: f32| pixels[(y as usize * columns + x as usize) * 4 + 3];
        let centre = layout.rect_of(Part::Close).expect("a close button").center();
        assert!(at(centre.x, centre.y) > 0, "the middle is lit");
        let reach = PLATE / 2.0;
        assert!(
            at(centre.x + reach - 3.0, centre.y + reach - 3.0) == 0,
            "a corner of the square around it is not"
        );
    }

    #[test]
    fn painting_leaves_the_strip_see_through_away_from_the_buttons() {
        let theme = Theme::light();
        let controls = Controls {
            icons: Some(icons()),
            ..controls()
        };
        let (width, height) = controls.size(&theme);
        let (columns, rows) = (width as usize, height as usize);
        let mut pixels = vec![0u8; columns * rows * 4];
        let mut canvas = Canvas::new(&mut pixels, columns, rows, columns * 4, 1.0);
        let layout = controls.layout(Rect::new(0.0, 0.0, width, height), &theme);
        controls.paint(&mut canvas, &layout, &theme);
        let at = |x: usize, y: usize| pixels[(y * columns + x) * 4 + 3];
        assert_eq!(at(0, 0), 0, "the strip has no background of its own");
        let close = layout.rect_of(Part::Close).expect("a close button");
        let center = close.center();
        assert!(at(center.x as usize, center.y as usize) > 0, "a glyph drew");
    }
}
