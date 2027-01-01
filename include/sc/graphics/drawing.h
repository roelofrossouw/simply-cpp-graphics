#pragma once

#include <sc/graphics/canvas.h>
#include <sc/graphics/paint.h>
#include <sc/graphics/text.h>

#include <sc/geometry/geometry.h>
#include <sc/geometry/transform.h>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace sc::graphics {
    /// A shape and how it looks, in a drawing; clip, when set, limits it to inside the clip.
    struct drawable {
        sc::shape shape;
        sc::graphics::appearance appearance;
        std::optional<path> clip;

        /// The shape's bounds within the clip's, the outline's width not included.
        [[nodiscard]] rect bounds() const;

        bool operator==(const drawable &) const = default;
    };

    /// A line of text and its fill, in a drawing.
    struct label {
        sc::graphics::text text;
        sc::graphics::fill fill{sc::color{0, 0, 0}}; // black; a literal, as paint.h's defaults are
        std::optional<path> clip;

        /// The box its glyphs take: its advance wide, from the font's ascender to its descender
        /// (estimated from the size when the font isn't installed), within the clip's bounds.
        [[nodiscard]] rect bounds() const;

        bool operator==(const label &other) const;
    };

    /// A raster image in a drawing: its unit square ((0, 0) its top-left corner, (1, 1) its
    /// bottom-right) through placement, so it moves, turns and mirrors as shapes do.
    struct figure {
        sc::graphics::bitmap bitmap;
        sc::transform placement;
        std::optional<path> clip;

        /// The placement that stretches the unit square over position.
        [[nodiscard]] static sc::transform filling(const rect &position);

        /// Where its corners land, within the clip's bounds.
        [[nodiscard]] rect bounds() const;

        bool operator==(const figure &) const = default;
    };

    class drawing;

    /// A drawing inside another by reference: its items through placement (from its own
    /// coordinates to the outer drawing's), so many places can share one drawing without copying
    /// it. sc::pdflite::writer writes a shared drawing into the file once and places it for each
    /// inset; other canvases draw its items (canvas::paint_drawing()).
    struct inset {
        std::shared_ptr<const drawing> picture;
        sc::transform placement;
        std::optional<path> clip;

        /// Where the drawing's frame lands, within the clip's bounds.
        [[nodiscard]] rect bounds() const;

        /// The same placement and clip of the same drawing, or of an equal one.
        bool operator==(const inset &other) const;
    };

    /// A picture as data: a page size and its items in order, drawables, labels, figures and insets. Draw it on any
    /// canvas, transform or flip it as a whole, read or write it as SVG. It's a canvas too: drawing on
    /// it records what's drawn, to measure, flip or replay later.
    ///
    ///     sc::graphics::drawing badge{{200, 100}};
    ///     badge.add(sc::rounded_rect{sc::rect{0, 0, 200, 100}, 12}, sc::graphics::appearance::filled(sc::color{"steelblue"}));
    ///     badge.add(sc::graphics::text{"simply-cpp", {20, 60}, sc::graphics::font::bold("sans-serif", 24)}, sc::color::White);
    ///     badge.flip_horizontal();                      // mirrored across its page
    ///     pdf.draw(badge, sc::rect{50, 50, 200, 100});  // scaled to fit, centred
    ///     badge.save_svg("badge.svg");
    class drawing : public canvas {
    public:
        using item = std::variant<drawable, label, figure, inset>;

        /// Empty, with no page: its bounds() stand in for one.
        drawing() = default;

        /// Empty, on a page this size (from the origin), in its own units.
        explicit drawing(sc::size page);

        drawing(const drawing &) = default;
        drawing(drawing &&) noexcept = default;
        drawing &operator=(const drawing &) = default;
        drawing &operator=(drawing &&) noexcept = default;

        /// Reads SVG: paths, basic shapes, text, groups, transforms, clip paths, <defs>/<use>, flat
        /// colours and opacity, presentation attributes, style="..." and <style> sheets (rules of
        /// simple selectors: a type, .class and #id, by specificity; no combinators, pseudo-classes
        /// or @media). Shapes keep their kind where their transform allows; a mask is read as a
        /// clip of its shapes. Text under a turned, skewed or mirrored transform is an inset turned
        /// with it; a <textPath>'s characters sit on its path (startOffset, text-anchor), each
        /// turned to the path's direction, still text (letters aren't bent; text beside a
        /// textPath in the same <text> is left out). The page is the
        /// width and height in pixels (units converted), the viewBox fitted into it; else the
        /// viewBox's size. Percentages in shapes, images, text and <use> are of the viewport (the
        /// viewBox, else the width and height; an inner <svg> has its own). Linear and radial gradients are read (stops, units, gradientTransform,
        /// href; a radial one's focus and fr), and images that are PNG or JPEG data: URIs (preserveAspectRatio
        /// too). Not read: spreadMethod (pad only), gradient strokes (their middle colour is), patterns, markers, filters.
        /// Throws std::runtime_error when it isn't SVG.
        ///
        /// TODO: masks by their luminance rather than as clips.
        [[nodiscard]] static drawing from_svg(std::string_view svg);

        /// Reads an SVG file; throws std::runtime_error when it can't be read or isn't SVG.
        [[nodiscard]] static drawing load_svg(const std::filesystem::path &file);

        /// As SVG, each shape its own element (a rotated_rect a rotated <rect>, a group a <g>, a
        /// figure an <image> of a data: URI), so from_svg() reads it back the same, a group as its
        /// shapes. Without a page, the page runs from the origin to what's drawn.
        [[nodiscard]] std::string to_svg() const;

        /// Writes to_svg() to a file; throws std::runtime_error when it can't.
        void save_svg(const std::filesystem::path &file) const;

        /// Its page's size, from the origin; empty for none.
        [[nodiscard]] sc::size page() const { return page_; }
        void page(const sc::size &value) { page_ = value; }

        /// Adds a shape as it is (drawing it through the canvas calls records the primitives: a
        /// rect as a polygon).
        void add(sc::shape shape, sc::graphics::appearance look = {}, std::optional<path> clip = {});

        /// Adds a line of text, black by default.
        void add(sc::graphics::text text, sc::graphics::fill fill = sc::color{0, 0, 0}, std::optional<path> clip = {});

        /// Adds a raster image stretched to fill position.
        void add(sc::graphics::bitmap picture, const rect &position, std::optional<path> clip = {});

        /// Adds a shared drawing through placement, by reference (an inset).
        void add(std::shared_ptr<const drawing> picture, const transform &placement, std::optional<path> clip = {});

        void add(item thing);

        [[nodiscard]] const std::vector<item> &items() const { return items_; }
        [[nodiscard]] std::size_t size() const { return items_.size(); }
        [[nodiscard]] bool empty() const { return items_.empty(); }
        void clear() { items_.clear(); }

        /// The area its items cover together; an empty rect when it has none.
        [[nodiscard]] rect bounds() const;

        /// Its page, from the origin; its bounds() when it has none.
        [[nodiscard]] rect frame() const;

        /// Every shape, figure and clip through the transform, outlines and text sizes scaled with
        /// it; a label moves to where its box lands, its glyphs not mirrored or turned. An inset's
        /// placement takes the transform on (its drawing, shared, stays). The page stays.
        drawing &apply(const transform &change);

        /// Mirrored about the middle of its page (of its bounds when it has none).
        drawing &flip_horizontal();
        drawing &flip_vertical();

        bool operator==(const drawing &other) const { return page_ == other.page_ && items_ == other.items_; }

        /// Recorded with what's drawn after it (the innermost clip only, while clips nest).
        void push_clip(const path &shape) override;

        void pop_clip() override;

    protected:
        // Recording: each primitive becomes an item, inside the innermost clip pushed.
        void paint_polygon(const polygon &shape, const sc::graphics::appearance &look) override;

        void paint_circle(const circle &shape, const sc::graphics::appearance &look) override;

        void paint_line(const line &shape, const sc::graphics::stroke &stroke) override;

        void paint_text(const text &sample, const sc::graphics::fill &fill) override;

        void paint_rounded_rect(const rounded_rect &shape, const sc::graphics::appearance &look) override;

        void paint_path(const path &shape, const sc::graphics::appearance &look) override;

        void paint_bitmap(const bitmap &picture, const transform &placement) override;

        // Recorded as an inset: the drawing stays shared.
        void paint_drawing(const std::shared_ptr<const drawing> &picture, const transform &placement) override;

        // By the font's measurements (font.h), as sc-pdflite and sc-mupdf measure.
        double measure_width(const text &sample) override;

        double measure_x_height(const font &font) override;

        double measure_cap_height(const font &font) override;

    private:
        sc::size page_;
        std::vector<item> items_;
        std::vector<path> clips_; // pushed while recording
    };
}
