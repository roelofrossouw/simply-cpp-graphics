#pragma once

#include <sc/core/color.h>
#include <sc/geometry/point.h>
#include <sc/geometry/transform.h>

#include <optional>
#include <variant>
#include <vector>

namespace sc::graphics {
    // Transparency is the colour's alpha, for strokes, fills and text alike: 0 leaves the part out.
    // sc-pdflite and sc-mupdf paint partly transparent colours as they are; sc-image paints them opaque.

    /// How overlapping parts of a filled path count as inside: nonzero (the default) or even-odd (a
    /// subpath inside another cuts a hole, as in a ring).
    enum class fill_rule { nonzero, even_odd };

    /// How a shape's outline is painted: a colour and a width in the canvas's units, centred on the
    /// edge. A transparent colour or a width of 0 leaves it out.
    ///
    ///     canvas.draw(box, sc::graphics::stroke{sc::color::Black, 0.5});
    ///
    /// Planned (an engine that can't do one draws the plain outline): dashes, caps and joins, a nib,
    /// gradient and pattern paint.
    class stroke {
    public:
        /// Black, 1 wide.
        stroke() = default;

        /// A colour converts to a stroke 1 wide.
        stroke(const sc::color &colour, const double width = 1) : colour_(colour), width_(width) {
        }

        static stroke none() { return {sc::color{0, 0, 0, 0}, 0}; }

        [[nodiscard]] const sc::color &colour() const { return colour_; }

        [[nodiscard]] double width() const { return width_; }

        [[nodiscard]] bool visible() const { return colour_.alpha() > 0 && width_ > 0; }

        bool operator==(const stroke &) const = default;

    private:
        // Literal values, not color::Black: a stroke at namespace scope elsewhere may be made before
        // sc-core's colour constants are.
        sc::color colour_{0, 0, 0};
        double width_ = 1;
    };

    /// A gradient's colour at an offset: 0 at its start, 1 at its end.
    struct gradient_stop {
        double offset; // 0 to 1
        sc::color colour;

        bool operator==(const gradient_stop &) const = default;
    };

    /// A colour changing along a line, from (offset 0) to (offset 1), in the canvas's coordinates;
    /// along any line across it the colour is the same, and past the ends the end colours carry on.
    ///
    ///     sc::graphics::linear_gradient green{{0, 100}, {0, 0}, {{0, sc::color{"#20b038"}}, {1, sc::color{"#60d66a"}}}};
    ///     canvas.draw(bubble, sc::graphics::appearance::filled(green));
    class linear_gradient {
    public:
        using stop = gradient_stop;

        /// The stops in order of offset (each kept within 0 to 1); none is black.
        linear_gradient(point from, point to, std::vector<stop> stops);

        [[nodiscard]] point from() const { return from_; }
        [[nodiscard]] point to() const { return to_; }
        [[nodiscard]] const std::vector<stop> &stops() const { return stops_; }

        /// How far along at is: 0 at from, 1 at to, below 0 or above 1 past them.
        [[nodiscard]] double offset_of(const point &at) const;

        /// The colour at offset, between the stops either side of it (each channel and alpha
        /// straight across).
        [[nodiscard]] sc::color colour_at(double offset) const;

        /// Through a transform, any: its colour lines stay parallel.
        [[nodiscard]] linear_gradient transformed(const transform &change) const;

        bool operator==(const linear_gradient &) const = default;

    private:
        point from_, to_;
        std::vector<stop> stops_;
    };

    /// A colour changing between two circles, as SVG's radialGradient and PDF's radial shading have
    /// it: offset 0 on the focus circle, 1 on the end circle, and in between on the circles between
    /// them (centres and radii straight across). Inside the focus circle the first colour carries on,
    /// outside the end circle the last. The circles are in the gradient's own space, which placement
    /// maps onto the canvas: a scale there makes them ellipses (CSS's radial-gradient(), an SVG
    /// gradient on an object's bounding box).
    ///
    ///     sc::graphics::radial_gradient glow{{50, 50}, 50, {{0, sc::color::White}, {1, sc::color{"#036"}}}};
    ///     canvas.draw(disk, sc::graphics::appearance::filled(glow));
    class radial_gradient {
    public:
        using stop = gradient_stop;

        /// Circles around one centre: from the centre itself (offset 0) to radius (offset 1).
        radial_gradient(point centre, double radius, std::vector<stop> stops, const transform &placement = {});

        /// From the focus circle (focus, focus_radius) to the end circle (centre, radius). Radii below
        /// 0 count as 0; stops as for linear_gradient.
        radial_gradient(point centre, double radius, point focus, double focus_radius, std::vector<stop> stops, const transform &placement = {});

        [[nodiscard]] point centre() const { return centre_; }
        [[nodiscard]] double radius() const { return radius_; }
        [[nodiscard]] point focus() const { return focus_; }
        [[nodiscard]] double focus_radius() const { return focus_radius_; }
        [[nodiscard]] const std::vector<stop> &stops() const { return stops_; }
        [[nodiscard]] const transform &placement() const { return placement_; }

        /// Where at is between the circles: the largest offset whose circle (radius 0 or more) passes
        /// through it; nothing where none does (outside both circles, when the focus circle isn't
        /// inside the end one).
        [[nodiscard]] std::optional<double> offset_of(const point &at) const;

        /// As for linear_gradient.
        [[nodiscard]] sc::color colour_at(double offset) const;

        /// Through a transform, any: the placement followed by change.
        [[nodiscard]] radial_gradient transformed(const transform &change) const;

        bool operator==(const radial_gradient &) const = default;

    private:
        point centre_;
        double radius_;
        point focus_;
        double focus_radius_;
        std::vector<stop> stops_;
        transform placement_;
    };

    /// A linear or a radial gradient, as a fill paints one.
    class gradient {
    public:
        gradient(const linear_gradient &linear) : kind_(linear) {
        }

        gradient(const radial_gradient &radial) : kind_(radial) {
        }

        /// Which it is: the one of these that isn't null.
        [[nodiscard]] const linear_gradient *linear() const { return std::get_if<linear_gradient>(&kind_); }
        [[nodiscard]] const radial_gradient *radial() const { return std::get_if<radial_gradient>(&kind_); }

        [[nodiscard]] const std::vector<gradient_stop> &stops() const;

        /// The colour painted at a point; nothing where a radial gradient paints nothing.
        [[nodiscard]] std::optional<sc::color> colour_at(const point &at) const;

        /// The colour at an offset, between the stops.
        [[nodiscard]] sc::color colour_at(double offset) const;

        [[nodiscard]] gradient transformed(const transform &change) const;

        /// Whether any stop is seen: not all transparent.
        [[nodiscard]] bool visible() const;

        bool operator==(const gradient &) const = default;

    private:
        std::variant<linear_gradient, radial_gradient> kind_;
    };

    /// How a shape's inside is painted: a colour or a gradient (linear or radial), and a fill rule.
    /// None (transparent) by default.
    ///
    ///     canvas.draw(ring, sc::graphics::appearance::filled(sc::graphics::fill{sc::color::Blue, sc::graphics::fill_rule::even_odd}));
    ///
    /// sc-image and sc-pdflite draw gradients; sc-mupdf fills with the gradient's middle colour for
    /// now. Planned: patterns and images (an engine that can't do one fills with the nearest flat
    /// colour).
    class fill {
    public:
        /// None: transparent.
        fill() = default;

        /// A colour converts to a fill, by the nonzero rule.
        fill(const sc::color &colour, const fill_rule rule = fill_rule::nonzero) : colour_(colour), rule_(rule) {
        }

        /// So does a gradient. Its middle colour stands in on a canvas that can't draw gradients.
        fill(const sc::graphics::gradient &paint, const fill_rule rule = fill_rule::nonzero)
            : colour_(paint.colour_at(0.5)), rule_(rule), gradient_(paint) {
        }

        fill(const linear_gradient &paint, const fill_rule rule = fill_rule::nonzero) : fill(sc::graphics::gradient{paint}, rule) {
        }

        fill(const radial_gradient &paint, const fill_rule rule = fill_rule::nonzero) : fill(sc::graphics::gradient{paint}, rule) {
        }

        static fill none() { return {}; }

        [[nodiscard]] const sc::color &colour() const { return colour_; }

        /// For paths; a canvas that flattens paths into separate polygons ignores it.
        [[nodiscard]] fill_rule rule() const { return rule_; }

        [[nodiscard]] const std::optional<sc::graphics::gradient> &gradient() const { return gradient_; }

        [[nodiscard]] bool visible() const { return gradient_ ? gradient_->visible() : colour_.alpha() > 0; }

        bool operator==(const fill &) const = default;

    private:
        sc::color colour_{0, 0, 0, 0};
        fill_rule rule_ = fill_rule::nonzero;
        std::optional<sc::graphics::gradient> gradient_;
    };

    /// How a shape looks: a stroke for its outline (black, 1 wide) and a fill for its inside (none).
    /// A colour or a stroke converts to an outline only; braces give both:
    ///
    ///     canvas.draw(box);                                                  // black outline
    ///     canvas.draw(box, sc::color::Red);                                  // red outline
    ///     canvas.draw(box, {sc::graphics::stroke{sc::color::Black, 2}, sc::color{0.9, 0.95, 1}});   // outline, fill
    ///     canvas.draw(dot, sc::graphics::appearance::filled(sc::color::Red));          // fill only
    class appearance {
    public:
        appearance() = default;

        /// An outline in this colour, 1 wide, and no fill.
        appearance(const sc::color &outline) : stroke_(outline) {
        }

        appearance(const sc::graphics::stroke &stroke, const sc::graphics::fill &fill = {}) : stroke_(stroke), fill_(fill) {
        }

        /// Only the inside: no outline.
        static appearance filled(const sc::graphics::fill &fill) { return {sc::graphics::stroke::none(), fill}; }

        static appearance none() { return {sc::graphics::stroke::none(), sc::graphics::fill::none()}; }

        [[nodiscard]] const sc::graphics::stroke &stroke() const { return stroke_; }
        const sc::graphics::stroke &stroke(const sc::graphics::stroke &value) { return stroke_ = value; }

        [[nodiscard]] const sc::graphics::fill &fill() const { return fill_; }
        const sc::graphics::fill &fill(const sc::graphics::fill &value) { return fill_ = value; }

        [[nodiscard]] bool visible() const { return stroke_.visible() || fill_.visible(); }

        bool operator==(const appearance &) const = default;

    private:
        sc::graphics::stroke stroke_;
        sc::graphics::fill fill_;
    };
}
