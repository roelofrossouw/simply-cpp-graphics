#include <sc/graphics/paint.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace sc::graphics {
    namespace {
        // Stops in order of offset, each within 0 to 1; none is black.
        std::vector<gradient_stop> ordered(std::vector<gradient_stop> stops) {
            for (auto &each: stops) each.offset = std::clamp(each.offset, 0.0, 1.0);
            std::ranges::stable_sort(stops, {}, &gradient_stop::offset);
            if (stops.empty()) stops.push_back({0, color{0, 0, 0}});
            return stops;
        }

        color colour_between(const std::vector<gradient_stop> &stops, const double offset) {
            if (offset <= stops.front().offset) return stops.front().colour;
            if (offset >= stops.back().offset) return stops.back().colour;
            const auto after = std::ranges::find_if(stops, [&](const gradient_stop &each) { return each.offset >= offset; });
            const auto &[end, high] = *after;
            const auto &[start, low] = *(after - 1);
            const double t = end > start ? (offset - start) / (end - start) : 1;
            const auto mix = [t](const double a, const double b) { return a + (b - a) * t; };
            return {mix(low.red(), high.red()), mix(low.green(), high.green()), mix(low.blue(), high.blue()), mix(low.alpha(), high.alpha())};
        }
    }

    linear_gradient::linear_gradient(const point from, const point to, std::vector<stop> stops)
        : from_(from), to_(to), stops_(ordered(std::move(stops))) {
    }

    double linear_gradient::offset_of(const point &at) const {
        const double dx = to_.x() - from_.x(), dy = to_.y() - from_.y(), length = dx * dx + dy * dy;
        if (length <= 0) return 0;
        return ((at.x() - from_.x()) * dx + (at.y() - from_.y()) * dy) / length;
    }

    color linear_gradient::colour_at(const double offset) const { return colour_between(stops_, offset); }

    linear_gradient linear_gradient::transformed(const transform &change) const {
        // The offset is a linear function of the point, t(x) = (x - from) . n with n = (to - from) / |to - from|^2.
        // Through the transform, t'(y) = t(T^-1 y) = y . g + k: a gradient from where t' = 0 along g, 1 / |g| long.
        const double dx = to_.x() - from_.x(), dy = to_.y() - from_.y(), length = dx * dx + dy * dy;
        if (length <= 0) return {change.apply(from_), change.apply(to_), stops_};
        const point n{dx / length, dy / length};
        const transform back = change.inverse();
        const point g{back.a() * n.x() + back.b() * n.y(), back.c() * n.x() + back.d() * n.y()};
        const double k = (back.e() - from_.x()) * n.x() + (back.f() - from_.y()) * n.y();
        const double g2 = g.x() * g.x() + g.y() * g.y();
        if (g2 <= 0) return {change.apply(from_), change.apply(to_), stops_};
        const point start{-k * g.x() / g2, -k * g.y() / g2};
        return {start, {start.x() + g.x() / g2, start.y() + g.y() / g2}, stops_};
    }

    radial_gradient::radial_gradient(const point centre, const double radius, std::vector<stop> stops, const transform &placement)
        : radial_gradient(centre, radius, centre, 0, std::move(stops), placement) {
    }

    radial_gradient::radial_gradient(const point centre, const double radius, const point focus, const double focus_radius, std::vector<stop> stops,
                                     const transform &placement)
        : centre_(centre), radius_(std::max(radius, 0.0)), focus_(focus), focus_radius_(std::max(focus_radius, 0.0)), stops_(ordered(std::move(stops))),
          placement_(placement) {
    }

    std::optional<double> radial_gradient::offset_of(const point &at) const {
        // The circle at offset t: centre f + t (c - f), radius r0 + t (r1 - r0). at is on it where
        // |at - f - t cd|^2 = (r0 + t dr)^2, a quadratic in t: a t^2 - 2 b t + k = 0.
        const point p = placement_.inverse().apply(at);
        const double cdx = centre_.x() - focus_.x(), cdy = centre_.y() - focus_.y(), dr = radius_ - focus_radius_;
        const double pdx = p.x() - focus_.x(), pdy = p.y() - focus_.y();
        const double a = cdx * cdx + cdy * cdy - dr * dr;
        const double b = pdx * cdx + pdy * cdy + focus_radius_ * dr;
        const double k = pdx * pdx + pdy * pdy - focus_radius_ * focus_radius_;
        const auto radius_at = [&](const double t) { return focus_radius_ + t * dr; };
        if (std::abs(a) < 1e-12) { // the circles touch inside: one answer
            if (std::abs(b) < 1e-12) return std::nullopt;
            const double t = k / (2 * b);
            return radius_at(t) >= 0 ? std::optional{t} : std::nullopt;
        }
        const double discriminant = b * b - a * k;
        if (discriminant < 0) return std::nullopt;
        const double root = std::sqrt(discriminant);
        const double high = (b + root) / a, low = (b - root) / a;
        const double first = std::max(high, low), second = std::min(high, low);
        if (radius_at(first) >= 0) return first;
        if (radius_at(second) >= 0) return second;
        return std::nullopt;
    }

    color radial_gradient::colour_at(const double offset) const { return colour_between(stops_, offset); }

    radial_gradient radial_gradient::transformed(const transform &change) const {
        return {centre_, radius_, focus_, focus_radius_, stops_, placement_.then(change)};
    }

    const std::vector<gradient_stop> &gradient::stops() const {
        return std::visit([](const auto &kind) -> const std::vector<gradient_stop> & { return kind.stops(); }, kind_);
    }

    std::optional<color> gradient::colour_at(const point &at) const {
        if (const auto *line = linear()) return line->colour_at(line->offset_of(at));
        const auto offset = radial()->offset_of(at);
        if (!offset) return std::nullopt;
        return radial()->colour_at(*offset);
    }

    color gradient::colour_at(const double offset) const { return colour_between(stops(), offset); }

    gradient gradient::transformed(const transform &change) const {
        return std::visit([&](const auto &kind) { return gradient{kind.transformed(change)}; }, kind_);
    }

    bool gradient::visible() const {
        return std::ranges::any_of(stops(), [](const gradient_stop &each) { return each.colour.alpha() > 0; });
    }
}
