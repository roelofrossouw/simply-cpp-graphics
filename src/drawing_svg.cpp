// Reading SVG into an sc::graphics::drawing, and writing one out as SVG.

#include <sc/graphics/drawing.h>

#include <sc/xml/xml.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <sstream>
#include <stdexcept>
#include <string>

namespace sc::graphics {
    namespace {
        bool is_space(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ','; }

        // Numbers one after the other, as SVG writes them: "1,2 3-4.5.5" is 1, 2, 3, -4.5, 0.5.
        class numbers {
        public:
            explicit numbers(const std::string_view text) : text_(text), at_(text_.c_str()) {
            }

            numbers(const numbers &) = delete;
            numbers &operator=(const numbers &) = delete;

            bool next(double &value) {
                skip();
                if (!*at_ || std::isalpha(static_cast<unsigned char>(*at_)) && *at_ != 'e' && *at_ != 'E') return false;
                char *end = nullptr;
                value = std::strtod(at_, &end);
                if (end == at_) return false;
                at_ = end;
                return true;
            }

            // An arc's flag: one 0 or 1, which may run straight into what follows ("a5 5 0 01 10 10").
            bool flag(bool &value) {
                skip();
                if (*at_ != '0' && *at_ != '1') return false;
                value = *at_++ == '1';
                return true;
            }

            bool command(char &letter) {
                skip();
                if (!std::isalpha(static_cast<unsigned char>(*at_)) || *at_ == 'e' || *at_ == 'E') return false;
                letter = *at_++;
                return true;
            }

            [[nodiscard]] bool done() {
                skip();
                return !*at_;
            }

        private:
            void skip() {
                while (*at_ && is_space(*at_)) ++at_;
            }

            std::string text_; // a copy: strtod() wants it to end in a null
            const char *at_;
        };

        double number(const std::string_view text, const double fallback = 0) {
            double value = fallback;
            numbers{text}.next(value);
            return value;
        }

        std::vector<double> number_list(const std::string_view text) {
            std::vector<double> values;
            numbers in{text};
            for (double value = 0; in.next(value);) values.push_back(value);
            return values;
        }

        std::string trimmed(const std::string &text);

        // A length in pixels (CSS's 96 per inch): a number with px, pt, pc, mm, cm or in; 0 for a
        // percentage or nothing, which the viewBox then decides.
        double length(const std::string_view given) {
            const std::string text{given};
            char *end = nullptr;
            const double value = std::strtod(text.c_str(), &end);
            if (end == text.c_str()) return 0;
            const std::string unit = trimmed(end);
            if (unit.empty() || unit == "px") return value;
            if (unit == "pt") return value * 96 / 72;
            if (unit == "pc") return value * 16;
            if (unit == "mm") return value * 96 / 25.4;
            if (unit == "cm") return value * 96 / 2.54;
            if (unit == "in") return value * 96;
            return 0; // %, em and the like
        }

        double angle_between(const double ux, const double uy, const double vx, const double vy) {
            return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
        }

        // An elliptical arc as cubic curves (SVG's endpoint form, as its spec converts it).
        void arc_to(path &shape, const point &from, double rx, double ry, const double rotation, const bool large, const bool sweep, const point &to) {
            if (from == to) return;
            rx = std::abs(rx);
            ry = std::abs(ry);
            if (rx == 0 || ry == 0) {
                shape.line_to(to);
                return;
            }
            const double phi = rotation * std::numbers::pi / 180, cos_phi = std::cos(phi), sin_phi = std::sin(phi);
            const double dx = (from.x() - to.x()) / 2, dy = (from.y() - to.y()) / 2;
            const double x1 = cos_phi * dx + sin_phi * dy, y1 = -sin_phi * dx + cos_phi * dy;
            if (const double reach = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry); reach > 1) { // radii too small: scaled up to reach
                rx *= std::sqrt(reach);
                ry *= std::sqrt(reach);
            }
            const double numerator = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
            const double denominator = rx * rx * y1 * y1 + ry * ry * x1 * x1;
            const double factor = (large == sweep ? -1 : 1) * std::sqrt(std::max(0.0, numerator / denominator));
            const double cx1 = factor * rx * y1 / ry, cy1 = -factor * ry * x1 / rx;
            const double cx = cos_phi * cx1 - sin_phi * cy1 + (from.x() + to.x()) / 2;
            const double cy = sin_phi * cx1 + cos_phi * cy1 + (from.y() + to.y()) / 2;
            const double start = angle_between(1, 0, (x1 - cx1) / rx, (y1 - cy1) / ry);
            double sweep_angle = angle_between((x1 - cx1) / rx, (y1 - cy1) / ry, (-x1 - cx1) / rx, (-y1 - cy1) / ry);
            if (!sweep && sweep_angle > 0) sweep_angle -= 2 * std::numbers::pi;
            if (sweep && sweep_angle < 0) sweep_angle += 2 * std::numbers::pi;

            // At most a quarter turn per curve.
            const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(sweep_angle) / (std::numbers::pi / 2) - 1e-9)));
            const double step = sweep_angle / pieces, k = 4.0 / 3 * std::tan(step / 4);
            const auto on = [&](const double t) {
                return point{cx + rx * std::cos(t) * cos_phi - ry * std::sin(t) * sin_phi, cy + rx * std::cos(t) * sin_phi + ry * std::sin(t) * cos_phi};
            };
            const auto along = [&](const double t) {
                return point{-rx * std::sin(t) * cos_phi - ry * std::cos(t) * sin_phi, -rx * std::sin(t) * sin_phi + ry * std::cos(t) * cos_phi};
            };
            for (int i = 0; i < pieces; ++i) {
                const double t1 = start + i * step, t2 = t1 + step;
                const point end = i == pieces - 1 ? to : on(t2);
                shape.cubic_to(on(t1) + along(t1) * k, end - along(t2) * k, end);
            }
        }

        // SVG path data: every command, relative ones and the shorthands included.
        path path_data(const std::string_view text) {
            path shape;
            numbers in{text};
            point current, start, last_control;
            char command = 0, previous = 0;
            while (!in.done()) {
                if (char letter = 0; in.command(letter)) command = letter;
                else if (!command) break; // numbers before any command: not path data
                const bool relative = std::islower(static_cast<unsigned char>(command));
                const point base = relative ? current : point{};
                double x = 0, y = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
                const char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(command)));
                switch (upper) {
                    case 'M':
                        if (!in.next(x) || !in.next(y)) return shape;
                        current = start = base + point{x, y};
                        shape.move_to(current);
                        command = relative ? 'l' : 'L'; // pairs after a move are lines
                        break;
                    case 'L':
                        if (!in.next(x) || !in.next(y)) return shape;
                        current = base + point{x, y};
                        shape.line_to(current);
                        break;
                    case 'H':
                        if (!in.next(x)) return shape;
                        current = {relative ? current.x() + x : x, current.y()};
                        shape.line_to(current);
                        break;
                    case 'V':
                        if (!in.next(y)) return shape;
                        current = {current.x(), relative ? current.y() + y : y};
                        shape.line_to(current);
                        break;
                    case 'C':
                        if (!in.next(x1) || !in.next(y1) || !in.next(x2) || !in.next(y2) || !in.next(x) || !in.next(y)) return shape;
                        last_control = base + point{x2, y2};
                        shape.cubic_to(base + point{x1, y1}, last_control, base + point{x, y});
                        current = base + point{x, y};
                        break;
                    case 'S': {
                        if (!in.next(x2) || !in.next(y2) || !in.next(x) || !in.next(y)) return shape;
                        const char before = static_cast<char>(std::toupper(static_cast<unsigned char>(previous)));
                        const point first = before == 'C' || before == 'S' ? current * 2 - last_control : current;
                        last_control = base + point{x2, y2};
                        shape.cubic_to(first, last_control, base + point{x, y});
                        current = base + point{x, y};
                        break;
                    }
                    case 'Q':
                    case 'T': {
                        point control;
                        if (upper == 'Q') {
                            if (!in.next(x1) || !in.next(y1)) return shape;
                            control = base + point{x1, y1};
                        } else {
                            const char before = static_cast<char>(std::toupper(static_cast<unsigned char>(previous)));
                            control = before == 'Q' || before == 'T' ? current * 2 - last_control : current;
                        }
                        if (!in.next(x) || !in.next(y)) return shape;
                        const point end = base + point{x, y};
                        shape.cubic_to(current + (control - current) * (2.0 / 3), end + (control - end) * (2.0 / 3), end); // as a cubic
                        last_control = control;
                        current = end;
                        break;
                    }
                    case 'A': {
                        double rx = 0, ry = 0, rotation = 0;
                        bool large = false, sweep = false;
                        if (!in.next(rx) || !in.next(ry) || !in.next(rotation) || !in.flag(large) || !in.flag(sweep) || !in.next(x) || !in.next(y))
                            return shape;
                        const point end = base + point{x, y};
                        arc_to(shape, current, rx, ry, rotation, large, sweep, end);
                        current = end;
                        break;
                    }
                    case 'Z':
                        shape.close();
                        current = start;
                        break;
                    default:
                        return shape; // not a path command
                }
                previous = command;
                if (upper == 'Z') command = 0; // a number after Z needs a new command
            }
            return shape;
        }

        // A transform attribute: matrix, translate, scale, rotate, skewX and skewY, applied right to left.
        transform transform_list(const std::string_view text) {
            transform combined;
            if (text.empty()) return combined;
            const std::string list{text};
            std::size_t at = 0;
            while (true) {
                const auto open = list.find('(', at);
                if (open == std::string::npos) break;
                const auto close = list.find(')', open);
                if (close == std::string::npos) break;
                std::string name = list.substr(at, open - at);
                name.erase(std::remove_if(name.begin(), name.end(), [](const char c) { return is_space(c); }), name.end());
                const auto v = number_list(std::string_view{list}.substr(open + 1, close - open - 1));
                const auto arg = [&](const std::size_t i, const double fallback = 0) { return i < v.size() ? v[i] : fallback; };
                transform step;
                if (name == "matrix" && v.size() == 6) step = transform{v[0], v[1], v[2], v[3], v[4], v[5]};
                else if (name == "translate") step = transform::translate(arg(0), arg(1));
                else if (name == "scale") step = transform::scale(arg(0, 1), arg(1, arg(0, 1)));
                else if (name == "rotate") step = transform::rotate(arg(0), {arg(1), arg(2)});
                else if (name == "skewX") step = transform{1, 0, std::tan(arg(0) * std::numbers::pi / 180), 1, 0, 0};
                else if (name == "skewY") step = transform{1, std::tan(arg(0) * std::numbers::pi / 180), 0, 1, 0, 0};
                combined = step.then(combined); // the rightmost applies first
                at = close + 1;
            }
            return combined;
        }

        std::string trimmed(const std::string &text) {
            const auto first = text.find_first_not_of(" \t\n\r");
            if (first == std::string::npos) return {};
            return text.substr(first, text.find_last_not_of(" \t\n\r") - first + 1);
        }

        // Where a <use> or a gradient refers to: href, or SVG 1.1's xlink:href.
        std::optional<std::string_view> href_of(const xml::element &element) {
            if (const auto href = element.attribute("href")) return href;
            return element.attribute("xlink:href");
        }

        // What "#id" or "url(#id)" points at.
        std::string reference(const std::string &value) {
            const auto hash = value.find('#');
            if (hash == std::string::npos) return {};
            auto id = value.substr(hash + 1);
            if (const auto end = id.find_first_of(")\"' "); end != std::string::npos) id.erase(end);
            return id;
        }

        // The paint and placement in effect for an element: what it inherits, plus its own.
        struct context {
            std::optional<color> fill = color{0, 0, 0}; // a gradient's middle colour when there's one
            std::optional<xml::element> fill_gradient; // a <linearGradient> or <radialGradient> the fill refers to
            fill_rule rule = fill_rule::nonzero;
            std::optional<color> stroke;
            double stroke_width = 1;
            double fill_opacity = 1, stroke_opacity = 1, opacity = 1;
            font lettering{"sans-serif", 16}; // SVG's default size
            std::string anchor = "start";
            transform placed; // from the element's own coordinates to the drawing's
            std::optional<path> clip;
        };

        class reader {
        public:
            explicit reader(drawing &into) : into_(into) {
            }

            void read(const xml::element &root) {
                index(root);
                read_stylesheets(root);
                context start;
                const auto box = number_list(root["viewBox"]);
                const double width = length(root["width"]), height = length(root["height"]);
                if (box.size() == 4 && box[2] > 0 && box[3] > 0) {
                    // The viewBox at the origin, fitted into the width and height when they're given
                    // (scaled evenly and centred, as SVG's preserveAspectRatio does by default).
                    const double page_width = width > 0 ? width : height > 0 ? box[2] * height / box[3] : box[2];
                    const double page_height = height > 0 ? height : width > 0 ? box[3] * width / box[2] : box[3];
                    const double scale = std::min(page_width / box[2], page_height / box[3]);
                    into_.page({page_width, page_height});
                    viewport_ = {box[2], box[3]};
                    start.placed = transform::translate(-box[0], -box[1])
                                       .then(transform::scale(scale))
                                       .then(transform::translate((page_width - box[2] * scale) / 2, (page_height - box[3] * scale) / 2));
                } else {
                    into_.page({width, height});
                    viewport_ = {width, height};
                }
                apply_paint(root, start);
                children(root, start);
            }

        private:
            drawing &into_;
            std::map<std::string, xml::element> ids_;
            int depth_ = 0; // of <use>, against references that loop
            // The viewport's size in user units, what percentages are of: the viewBox's, or else the
            // width and height (an inner <svg> has its own).
            sc::size viewport_{0, 0};

            enum class axis { x, y, other };

            // A coordinate or length in user units, or a percentage of the viewport: of its width for
            // x, its height for y, and for anything else (a radius) of its diagonal over √2, as SVG has
            // it. Units other than % are taken as user units.
            [[nodiscard]] double coordinate(const std::string_view text, const axis along, const double fallback = 0) const {
                const double value = number(text, fallback);
                if (text.find('%') == std::string_view::npos) return value;
                const double width = viewport_.width(), height = viewport_.height();
                const double base = along == axis::x ? width : along == axis::y ? height : std::sqrt((width * width + height * height) / 2);
                return value / 100 * base;
            }

            // An attribute's axis by its name: x, cx, x1, x2, width and rx along x, their y kin along y.
            static axis axis_of(const std::string_view name) {
                if (name == "x" || name == "cx" || name == "x1" || name == "x2" || name == "width" || name == "rx") return axis::x;
                if (name == "y" || name == "cy" || name == "y1" || name == "y2" || name == "height" || name == "ry") return axis::y;
                return axis::other;
            }

            // A width or height with its units (length()), or a percentage of the viewport.
            [[nodiscard]] double extent(const std::string_view text, const axis along) const {
                return text.find('%') == std::string_view::npos ? length(text) : coordinate(text, along);
            }

            void index(const xml::element &element) {
                if (const auto id = element.attribute("id")) ids_.emplace(std::string{*id}, element);
                for (const auto child: element.children()) index(child);
            }

            // The element "#id" or "url(#id)" points at; nullptr when there's none.
            const xml::element *referenced(const std::string &value) const {
                const auto found = ids_.find(reference(value));
                return found == ids_.end() ? nullptr : &found->second;
            }

            // The element a <use> or gradient's href points at; nullptr when there's none.
            const xml::element *linked(const xml::element &element) const {
                const auto href = href_of(element);
                return href ? referenced(std::string{*href}) : nullptr;
            }

            // A rule of a <style> sheet, for one simple selector: a type (or *), an id and classes,
            // together (rect.a.b, #c, .d); its declarations as a style="..." has them.
            struct rule {
                std::string type, id;
                std::vector<std::string> classes;
                int specificity = 0;
                xml::style declarations;
            };
            std::vector<rule> rules_; // in the order they're written: a later one wins a tie

            void read_stylesheets(const xml::element &element) {
                if (element.is("style")) read_stylesheet(element.text());
                for (const auto child: element.children()) read_stylesheets(child);
            }

            // CSS: rules of simple selectors, comma-separated; comments, at-rules (@media, @font-face,
            // @import) and selectors with combinators, pseudo-classes or attributes are left out.
            void read_stylesheet(std::string_view css) {
                std::string text;
                for (std::size_t i = 0; i < css.size(); ++i) { // without comments
                    if (css.compare(i, 2, "/*") == 0) {
                        const auto end = css.find("*/", i + 2);
                        if (end == std::string_view::npos) break;
                        i = end + 1;
                        continue;
                    }
                    text += css[i];
                }
                std::size_t at = 0;
                while (at < text.size()) {
                    const auto open = text.find('{', at);
                    if (open == std::string::npos) break;
                    const std::string selectors = trimmed(text.substr(at, open - at));
                    // Its block, braces inside it (an at-rule's) matched.
                    std::size_t close = open + 1;
                    for (int depth = 1; close < text.size(); ++close) {
                        if (text[close] == '{') ++depth;
                        else if (text[close] == '}' && --depth == 0) break;
                    }
                    const std::string block = text.substr(open + 1, close - open - 1);
                    at = close + 1;
                    if (selectors.empty() || selectors.front() == '@') continue;
                    std::size_t start = 0;
                    while (start <= selectors.size()) {
                        auto end = selectors.find(',', start);
                        if (end == std::string::npos) end = selectors.size();
                        if (auto parsed = simple_selector(trimmed(selectors.substr(start, end - start)))) {
                            parsed->declarations = xml::style{block};
                            rules_.push_back(std::move(*parsed));
                        }
                        start = end + 1;
                    }
                }
            }

            static std::optional<rule> simple_selector(const std::string &selector) {
                if (selector.empty() || selector.find_first_of(" \t\n\r>+~:[") != std::string::npos) return std::nullopt;
                rule out;
                std::size_t i = 0;
                const auto name_end = [&](std::size_t from) { return std::min(selector.find_first_of(".#", from), selector.size()); };
                if (selector[0] != '.' && selector[0] != '#') {
                    i = name_end(0);
                    out.type = selector.substr(0, i);
                    if (out.type == "*") out.type.clear();
                    else out.specificity += 1;
                }
                while (i < selector.size()) {
                    const char kind = selector[i];
                    const auto end = name_end(i + 1);
                    const std::string name = selector.substr(i + 1, end - i - 1);
                    if (name.empty()) return std::nullopt;
                    if (kind == '#') {
                        out.id = name;
                        out.specificity += 100;
                    } else {
                        out.classes.push_back(name);
                        out.specificity += 10;
                    }
                    i = end;
                }
                return out;
            }

            static bool matches(const rule &which, const xml::element &element) {
                if (!which.type.empty() && element.name() != which.type) return false;
                if (!which.id.empty() && element.attribute("id").value_or("") != which.id) return false;
                if (which.classes.empty()) return true;
                const auto classes = element.attribute("class");
                if (!classes) return false;
                return std::ranges::all_of(which.classes, [&](const std::string &wanted) {
                    std::size_t start = 0;
                    const std::string_view list = *classes;
                    while (start < list.size()) {
                        const auto blank = std::min(list.find_first_of(" \t\n\r", start), list.size());
                        if (list.substr(start, blank - start) == wanted) return true;
                        start = blank + 1;
                    }
                    return false;
                });
            }

            // A property: from style="..." first (it wins), then the <style> sheets' rules (the most
            // specific, then the last), then the presentation attribute.
            std::optional<std::string> property(const xml::element &element, const std::string &name) const {
                if (auto declared = element.style().value(name)) return std::move(*declared); // a copy, from the temporary style
                const rule *best = nullptr;
                for (const auto &each: rules_)
                    if ((!best || each.specificity >= best->specificity) && each.declarations.contains(name) && matches(each, element)) best = &each;
                if (best) {
                    std::string value = trimmed(std::string{*best->declarations.value(name)});
                    if (const auto important = value.find("!important"); important != std::string::npos) value = trimmed(value.substr(0, important));
                    return value;
                }
                if (const auto value = element.attribute(name)) return trimmed(std::string{*value});
                return std::nullopt;
            }

            // A fill or stroke: a colour, none, or a gradient. A <linearGradient> or <radialGradient> comes
            // back in gradient (when that's given), with its middle colour as the flat one; a pattern is
            // its fallback colour, if any.
            std::optional<color> paint(const std::string &value, const std::optional<color> &inherited,
                                       std::optional<xml::element> *gradient = nullptr) const {
                if (gradient) gradient->reset();
                if (value == "none" || value == "transparent") return std::nullopt;
                if (value == "inherit") return inherited;
                if (value == "currentColor") return color{0, 0, 0};
                if (value.starts_with("url(")) {
                    if (const auto *used = referenced(value); used && (used->is("linearGradient") || used->is("radialGradient"))) {
                        if (gradient) *gradient = *used;
                        return linear_gradient{{0, 0}, {1, 0}, stops_of(*used)}.colour_at(0.5);
                    }
                    const auto after = trimmed(value.substr(value.find(')') + 1));
                    if (after.empty()) return std::nullopt;
                    return paint(after, inherited);
                }
                try {
                    return color::from_string(value);
                } catch (const std::exception &) {
                    return inherited;
                }
            }

            void apply_paint(const xml::element &element, context &now) const {
                if (const auto v = property(element, "fill")) {
                    std::optional<xml::element> gradient;
                    now.fill = paint(*v, now.fill, &gradient);
                    if (*v != "inherit") now.fill_gradient = gradient;
                }
                if (const auto v = property(element, "stroke")) now.stroke = paint(*v, now.stroke); // TODO: gradient strokes
                if (const auto v = property(element, "fill-rule")) now.rule = *v == "evenodd" ? fill_rule::even_odd : fill_rule::nonzero;
                if (const auto v = property(element, "stroke-width")) now.stroke_width = number(*v, now.stroke_width);
                if (const auto v = property(element, "fill-opacity")) now.fill_opacity = number(*v, 1);
                if (const auto v = property(element, "stroke-opacity")) now.stroke_opacity = number(*v, 1);
                if (const auto v = property(element, "opacity")) now.opacity *= number(*v, 1);
                if (const auto v = property(element, "font-family")) {
                    auto family = trimmed(v->substr(0, v->find(','))); // the first of a list
                    family.erase(std::remove(family.begin(), family.end(), '\''), family.end());
                    family.erase(std::remove(family.begin(), family.end(), '"'), family.end());
                    if (!family.empty()) now.lettering.family = family;
                }
                if (const auto v = property(element, "font-size")) now.lettering.size = number(*v, now.lettering.size);
                if (const auto v = property(element, "font-weight")) {
                    if (*v == "bold") now.lettering.weight = 700;
                    else if (*v == "normal") now.lettering.weight = 400;
                    else now.lettering.weight = static_cast<int>(number(*v, now.lettering.weight));
                }
                if (const auto v = property(element, "font-style")) now.lettering.italic = *v == "italic" || *v == "oblique";
                if (const auto v = property(element, "text-anchor")) now.anchor = *v;
                now.placed = transform_list(element["transform"]).then(now.placed);
                auto clip = property(element, "clip-path");
                if (!clip || *clip == "none") clip = property(element, "mask");
                if (clip && *clip != "none") {
                    if (const auto *found = referenced(*clip)) now.clip = clip_path(*found, now.placed);
                }
            }

            static color with_opacity(const color &colour, const double opacity) {
                if (opacity >= 1) return colour; // as it is: rebuilding it from its channels could round it
                return {colour.red(), colour.green(), colour.blue(), colour.alpha() * std::clamp(opacity, 0.0, 1.0)};
            }

            [[nodiscard]] appearance look(const context &now, const bool fills = true) const {
                const double scale = now.placed.scale_factor();
                return {now.stroke ? sc::graphics::stroke{with_opacity(*now.stroke, now.stroke_opacity * now.opacity), now.stroke_width * scale} : sc::graphics::stroke::none(),
                        fills && now.fill ? sc::graphics::fill{with_opacity(*now.fill, now.fill_opacity * now.opacity), now.rule} : sc::graphics::fill::none()};
            }

            // A gradient's attribute, from it or the gradients it refers to with href, nearest first.
            std::optional<std::string_view> gradient_attribute(const xml::element &gradient, const char *name) const {
                const xml::element *at = &gradient;
                for (int depth = 0; at && depth < 8; ++depth) {
                    if (const auto value = at->attribute(name)) return value;
                    at = linked(*at);
                }
                return std::nullopt;
            }

            // Its <stop>s, or those of the gradient it refers to with href (the first that has any).
            std::vector<linear_gradient::stop> stops_of(const xml::element &gradient) const {
                const xml::element *at = &gradient;
                for (int depth = 0; at && depth < 8; ++depth) {
                    std::vector<linear_gradient::stop> stops;
                    for (const auto child: at->children("stop")) {
                        const auto offset = child.attribute("offset");
                        double where = number(offset.value_or(""));
                        if (offset && offset->find('%') != std::string_view::npos) where /= 100;
                        color colour{0, 0, 0};
                        if (const auto v = property(child, "stop-color")) {
                            if (const auto c = paint(*v, colour)) colour = *c;
                        }
                        if (const auto v = property(child, "stop-opacity")) colour = with_opacity(colour, number(*v, 1));
                        stops.push_back({where, colour});
                    }
                    if (!stops.empty()) return stops;
                    at = linked(*at);
                }
                return {};
            }

            // A <linearGradient> or <radialGradient> for a shape drawn so (in its own coordinates, placed by
            // now.placed): in the shape's bounding box (objectBoundingBox, the default) or in user space,
            // through gradientTransform. Nothing for a shape without an area to spread it over.
            std::optional<sc::graphics::gradient> gradient_for(const xml::element &gradient, const shape &local, const context &now) const {
                const bool user_space = gradient_attribute(gradient, "gradientUnits") == "userSpaceOnUse";
                const auto coordinate = [&](const char *name, const double fallback) {
                    const auto value = gradient_attribute(gradient, name);
                    if (!value) return fallback;
                    double v = number(*value);
                    if (value->find('%') != std::string_view::npos) v /= 100; // of the box (or, in user space, roughly of the page)
                    return v;
                };
                transform frame;
                if (!user_space) {
                    const rect box = local.bounds();
                    if (box.width() <= 0 || box.height() <= 0) return std::nullopt;
                    frame = figure::filling(box);
                }
                auto stops = stops_of(gradient);
                const double opacity = now.fill_opacity * now.opacity;
                for (auto &stop: stops) stop.colour = with_opacity(stop.colour, opacity);
                const transform whole = transform_list(gradient_attribute(gradient, "gradientTransform").value_or("")).then(frame).then(now.placed);
                try {
                    if (gradient.is("radialGradient")) {
                        (void) whole.inverse(); // throws for a transform that squashes it flat
                        // cx, cy and r default to 50%; the focus (fx, fy) to the centre, fr to 0.
                        const point centre{coordinate("cx", 0.5), coordinate("cy", 0.5)};
                        const point focus{coordinate("fx", centre.x()), coordinate("fy", centre.y())};
                        return radial_gradient{centre, coordinate("r", 0.5), focus, coordinate("fr", 0), stops, whole};
                    }
                    return linear_gradient{{coordinate("x1", 0), coordinate("y1", 0)}, {coordinate("x2", 1), coordinate("y2", 0)}, stops}.transformed(whole);
                } catch (const std::domain_error &) { // a transform that squashes it flat
                    return std::nullopt;
                }
            }

            // A basic shape or path in the element's own coordinates; nothing for anything else.
            std::optional<shape> geometry_of(const xml::element &element) const {
                const auto name = element.name();
                const auto at = [&](const char *attribute, const double fallback = 0) {
                    return coordinate(element[attribute], axis_of(attribute), fallback);
                };
                if (name == "rect") {
                    const rect box{at("x"), at("y"), at("width"), at("height")};
                    if (box.width() <= 0 || box.height() <= 0) return std::nullopt;
                    const double radius = element.attribute("rx") ? at("rx") : at("ry"); // rx and ry the same; an ellipse's corners aren't kept
                    if (radius > 0) return shape{rounded_rect{box, radius}};
                    return shape{box};
                }
                if (name == "circle") {
                    if (at("r") <= 0) return std::nullopt;
                    return shape{circle{{at("cx"), at("cy")}, at("r")}};
                }
                if (name == "ellipse") {
                    const double rx = at("rx"), ry = at("ry");
                    if (rx <= 0 || ry <= 0) return std::nullopt;
                    const point centre{at("cx"), at("cy")};
                    return shape{transform::scale(1, ry / rx, centre).apply(to_path(circle{centre, rx}))};
                }
                if (name == "line") return shape{line{{at("x1"), at("y1")}, {at("x2"), at("y2")}}};
                if (name == "polygon" || name == "polyline") {
                    std::vector<point> corners;
                    numbers in{element["points"]};
                    for (double x = 0, y = 0; in.next(x) && in.next(y);) corners.emplace_back(x, y);
                    if (corners.size() < 2) return std::nullopt;
                    if (name == "polygon") return shape{polygon{std::move(corners)}};
                    path open;
                    for (const auto &corner: corners) open.line_to(corner);
                    return shape{open};
                }
                if (name == "path") {
                    auto data = path_data(element["d"]);
                    if (data.empty()) return std::nullopt;
                    return shape{std::move(data)};
                }
                return std::nullopt;
            }

            // A clipPath's (or mask's) shapes as one path in the drawing's coordinates. A mask is taken
            // as a clip of its shapes, their luminance aside: that's what icon exports (Sketch's) use
            // masks for.
            std::optional<path> clip_path(const xml::element &clip, const transform &placed) const {
                path outline;
                collect(clip, transform_list(clip["transform"]).then(placed), outline, 0);
                if (outline.empty()) return std::nullopt;
                return outline;
            }

            // Every shape under parent, through <g> and <use>, into outline.
            void collect(const xml::element &parent, const transform &placed, path &outline, const int depth) const {
                if (depth > 16) return;
                for (const auto child: parent.children()) {
                    const auto name = child.name();
                    const transform own = transform_list(child["transform"]).then(placed);
                    if (name == "g") {
                        collect(child, own, outline, depth + 1);
                    } else if (name == "use") {
                        const auto *found = linked(child);
                        if (!found) continue;
                        const auto &used = *found;
                        const transform moved = transform::translate(coordinate(child["x"], axis::x), coordinate(child["y"], axis::y)).then(own);
                        if (const auto shape = geometry_of(used))
                            outline.append(to_path(transform_list(used["transform"]).then(moved).apply(*shape)));
                        else
                            collect(used, transform_list(used["transform"]).then(moved), outline, depth + 1);
                    } else if (const auto shape = geometry_of(child)) {
                        outline.append(to_path(own.apply(*shape)));
                    }
                }
            }

            void children(const xml::element &parent, const context &now) {
                for (const auto child: parent.children()) element(child, now);
            }

            // Its text, its descendants' included, as SVG renders it.
            static std::string text_of(const xml::element &node) {
                const std::string all = node.text();
                // Runs of white space as one space.
                std::string collapsed;
                for (const char c: all) {
                    const bool blank = c == ' ' || c == '\n' || c == '\t' || c == '\r';
                    if (blank && (collapsed.empty() || collapsed.back() == ' ')) continue;
                    collapsed += blank ? ' ' : c;
                }
                return trimmed(collapsed);
            }

            // An <image> of a PNG or JPEG data: URI, in its box by preserveAspectRatio: stretched
            // for "none", else fitted ("meet") or filling it and clipped ("slice"), aligned by
            // xMin/xMid/xMax and YMin/YMid/YMax.
            // TODO: images in files (from_svg has no folder to find them in), opacity.
            void image(const xml::element &node, const context &now) {
                const auto href = href_of(node);
                if (!href || !href->starts_with("data:")) return;
                std::optional<bitmap> picture;
                try {
                    picture = bitmap::from_data_uri(*href);
                } catch (const std::runtime_error &) {
                    return; // not a PNG or JPEG: left out, as a viewer leaves out what it can't show
                }
                const sc::size natural = picture->size();
                const rect box{coordinate(node["x"], axis::x), coordinate(node["y"], axis::y), extent(node.attribute("width", ""), axis::x),
                               extent(node.attribute("height", ""), axis::y)};
                const double width = box.width() > 0 ? box.width() : natural.width();
                const double height = box.height() > 0 ? box.height() : natural.height();
                const rect frame{box.left(), box.top(), width, height};
                const std::string_view aspect = node.attribute("preserveAspectRatio", "xMidYMid meet");
                rect placed = frame;
                std::optional<path> clip = now.clip;
                if (!aspect.starts_with("none")) {
                    const bool slice = aspect.find("slice") != std::string_view::npos;
                    const double scale = slice ? std::max(width / natural.width(), height / natural.height())
                                               : std::min(width / natural.width(), height / natural.height());
                    const auto along = [&](const std::string_view low, const std::string_view high) {
                        if (aspect.find(low) != std::string_view::npos) return 0.0;
                        if (aspect.find(high) != std::string_view::npos) return 1.0;
                        return 0.5;
                    };
                    placed = rect{frame.left() + (width - natural.width() * scale) * along("xMin", "xMax"),
                                  frame.top() + (height - natural.height() * scale) * along("YMin", "YMax"),
                                  natural.width() * scale, natural.height() * scale};
                    if (slice && !clip) clip = now.placed.apply(to_path(frame));
                }
                into_.add(figure{std::move(*picture), figure::filling(placed).then(now.placed), clip});
            }

            // Moved back by its width for text-anchor middle (half) and end.
            static void anchored(text &sample, const std::string_view anchor) {
                if (anchor == "middle" || anchor == "end") {
                    const double width = label{sample}.bounds().width();
                    sample.position.x(sample.position.x() - (anchor == "middle" ? width / 2 : width));
                }
            }

            // Text in the element's coordinates drawn through m, in now's fill and clip.
            void place(text sample, const transform &m, const context &now) {
                const sc::graphics::fill paint{with_opacity(*now.fill, now.fill_opacity * now.opacity)};
                constexpr double close = 1e-9;
                if (std::abs(m.b()) < close && std::abs(m.c()) < close && m.a() > 0 && std::abs(m.a() - m.d()) < close * std::max(1.0, m.a())) {
                    // Upright, evenly scaled: the text where it lands, its size scaled.
                    sample.font.size *= m.scale_factor();
                    sample.position = m.apply(sample.position);
                    into_.add(std::move(sample), paint, now.clip);
                    return;
                }
                // Turned, skewed, mirrored or stretched: the text as written, in a drawing of its
                // own placed through the transform (in a PDF a form, its glyphs turned with it).
                // Its page holds it with room around, for what bounds() may not (overhang).
                const rect box = label{sample}.bounds();
                const double room = 0.5 * sample.font.size + 2;
                sample.position = point{sample.position.x() - box.left() + room, sample.position.y() - box.top() + room};
                auto own = std::make_shared<drawing>();
                own->page({box.width() + 2 * room, box.height() + 2 * room});
                own->add(std::move(sample), paint);
                into_.add(std::shared_ptr<const drawing>{std::move(own)}, transform::translate(box.left() - room, box.top() - room).then(m), now.clip);
            }

            // A <textPath>'s text along the shape it refers to: each character's middle on the path
            // at its distance along it (from startOffset, moved back for text-anchor middle or end),
            // turned to the path's direction there; characters off either end aren't drawn, as SVG
            // has it. Each stays text (turned ones in insets). Advances are those of the text so far,
            // so kerning is kept; letters aren't bent, and method/spacing/side are taken as their
            // defaults (align, auto, left).
            void text_path(const xml::element &node, const context &outer) {
                context now = outer;
                apply_paint(node, now);
                if (!now.fill) return;
                const auto *found = linked(node);
                if (!found) return;
                const auto shape = geometry_of(*found);
                if (!shape) return;
                const path route = to_path(transform_list((*found)["transform"]).apply(*shape));
                // The path as straight pieces, with the distance along it where each starts.
                struct piece {
                    point from, to;
                    double start, length;
                };
                std::vector<piece> pieces;
                double total = 0;
                for (const auto &outline: route.flattened(0.05)) {
                    const auto &corners = outline.points;
                    const auto add = [&](const point &a, const point &b) {
                        const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
                        if (length <= 0) return;
                        pieces.push_back({a, b, total, length});
                        total += length;
                    };
                    for (std::size_t i = 1; i < corners.size(); ++i) add(corners[i - 1], corners[i]);
                    if (outline.closed && corners.size() > 2) add(corners[corners.size() - 1], corners[0]);
                }
                if (pieces.empty()) return;
                const auto content = text_of(node);
                if (content.empty()) return;
                const auto width_of = [&](const std::string &part) { return label{text{part, {0, 0}, now.lettering}}.bounds().width(); };
                const std::string_view offset = node.attribute("startOffset", "0");
                double start = offset.find('%') != std::string_view::npos ? number(offset) / 100 * total : number(offset);
                const double whole = width_of(content);
                if (now.anchor == "middle") start -= whole / 2;
                else if (now.anchor == "end") start -= whole;
                double before = 0; // the advance of the text before this character
                for (std::size_t at = 0; at < content.size();) {
                    std::size_t next = at + 1; // one UTF-8 character, with the marks that follow it
                    while (next < content.size() && (static_cast<unsigned char>(content[next]) & 0xC0) == 0x80) ++next;
                    while (next + 1 < content.size() && static_cast<unsigned char>(content[next]) == 0xCC) { // U+0300-U+033F combining marks
                        next += 2;
                        while (next < content.size() && (static_cast<unsigned char>(content[next]) & 0xC0) == 0x80) ++next;
                    }
                    const double after = width_of(content.substr(0, next));
                    const double advance = after - before;
                    const double middle = start + before + advance / 2;
                    const std::string character = content.substr(at, next - at);
                    before = after;
                    at = next;
                    if (character == " " || middle < 0 || middle > total) continue;
                    const auto piece = std::ranges::upper_bound(pieces, middle, {}, &piece::start) - 1;
                    const double t = (middle - piece->start) / piece->length;
                    const double dx = (piece->to.x() - piece->from.x()) / piece->length, dy = (piece->to.y() - piece->from.y()) / piece->length;
                    const point on{piece->from.x() + (piece->to.x() - piece->from.x()) * t, piece->from.y() + (piece->to.y() - piece->from.y()) * t};
                    const double degrees = std::atan2(dy, dx) * 180 / std::numbers::pi;
                    // Drawn at the origin, its middle there, then turned and moved onto the path.
                    text sample{character, {-advance / 2, 0}, now.lettering};
                    place(std::move(sample), transform::rotate(degrees).then(transform::translate(on.x(), on.y())).then(now.placed), now);
                }
            }

            void element(const xml::element &node, const context &inherited) {
                const auto name = node.name();
                if (name == "defs" || name == "clipPath" || name == "symbol" || name == "title" || name == "desc" || name == "metadata" ||
                    name == "style" || name == "linearGradient" || name == "radialGradient" || name == "pattern" || name == "marker" ||
                    name == "mask" || name == "filter")
                    return; // not drawn where they are
                context now = inherited;
                if (name == "use") {
                    const auto *found = linked(node);
                    if (!found || depth_ > 16) return;
                    now.placed = transform::translate(coordinate(node["x"], axis::x), coordinate(node["y"], axis::y)).then(now.placed);
                    apply_paint(node, now);
                    ++depth_;
                    if (found->is("symbol")) {
                        // Its viewBox fitted into the <use>'s width and height (the viewport's by
                        // default), evenly and centred as preserveAspectRatio's default has it.
                        const sc::size outer = viewport_;
                        const auto box = number_list((*found)["viewBox"]);
                        if (box.size() == 4 && box[2] > 0 && box[3] > 0) {
                            const double width = extent(node.attribute("width", "100%"), axis::x), height = extent(node.attribute("height", "100%"), axis::y);
                            if (width > 0 && height > 0) {
                                const double scale = std::min(width / box[2], height / box[3]);
                                now.placed = transform::translate(-box[0], -box[1])
                                                 .then(transform::scale(scale))
                                                 .then(transform::translate((width - box[2] * scale) / 2, (height - box[3] * scale) / 2))
                                                 .then(now.placed);
                            }
                            viewport_ = {box[2], box[3]};
                        }
                        children(*found, now);
                        viewport_ = outer;
                    } else {
                        element(*found, now);
                    }
                    --depth_;
                    return;
                }
                if (name == "svg") now.placed = transform::translate(coordinate(node["x"], axis::x), coordinate(node["y"], axis::y)).then(now.placed);
                apply_paint(node, now);
                if (name == "svg") { // a viewport of its own: its viewBox's, or its width and height
                    const sc::size outer = viewport_;
                    const auto box = number_list(node["viewBox"]);
                    if (box.size() == 4 && box[2] > 0 && box[3] > 0) viewport_ = {box[2], box[3]};
                    else viewport_ = {extent(node.attribute("width", "100%"), axis::x), extent(node.attribute("height", "100%"), axis::y)};
                    children(node, now);
                    viewport_ = outer;
                    return;
                }
                if (name == "g" || name == "a" || name == "switch") {
                    children(node, now);
                    return;
                }
                if (name == "text") {
                    if (!now.fill) return;
                    bool along = false;
                    for (const auto child: node.children())
                        if (child.is("textPath")) {
                            along = true;
                            text_path(child, now);
                        }
                    if (along) return; // the text beside a textPath is left out (TODO)
                    auto content = text_of(node);
                    if (content.empty()) return;
                    const point at{coordinate(node["x"], axis::x), coordinate(node["y"], axis::y)};
                    text sample{std::move(content), at, now.lettering};
                    anchored(sample, now.anchor);
                    place(std::move(sample), now.placed, now);
                    return;
                }
                if (name == "image") {
                    image(node, now);
                    return;
                }
                if (const auto found = geometry_of(node)) {
                    auto appearance = look(now, name != "line");
                    if (now.fill_gradient && appearance.fill().visible()) {
                        if (const auto gradient = gradient_for(*now.fill_gradient, *found, now)) appearance.fill(sc::graphics::fill{*gradient, now.rule});
                    }
                    if (appearance.visible()) into_.add(now.placed.apply(*found), appearance, now.clip);
                }
            }
        };

        std::string format(const double value) {
            std::ostringstream out;
            out << std::setprecision(10) << (std::abs(value) < 1e-10 ? 0.0 : value);
            return out.str();
        }

        std::string format(const point &p) { return format(p.x()) + " " + format(p.y()); }

        std::string escaped(const std::string &text) {
            std::string out;
            for (const char c: text) {
                switch (c) {
                    case '&': out += "&amp;"; break;
                    case '<': out += "&lt;"; break;
                    case '>': out += "&gt;"; break;
                    case '"': out += "&quot;"; break;
                    default: out += c;
                }
            }
            return out;
        }

        std::string attribute(const std::string &name, const std::string &value) { return " " + name + "=\"" + value + "\""; }

        std::string path_d(const path &shape) {
            std::string d;
            for (const auto &step: shape.steps()) {
                if (!d.empty()) d += ' ';
                switch (step.type) {
                    case path::kind::move: d += "M" + format(step.to); break;
                    case path::kind::line: d += "L" + format(step.to); break;
                    case path::kind::cubic: d += "C" + format(step.first) + " " + format(step.second) + " " + format(step.to); break;
                    case path::kind::close: d += "Z"; break;
                }
            }
            return d;
        }

        std::string colour_attributes(const std::string &name, const color &colour) {
            std::string out = attribute(name, colour.to_hex());
            if (colour.alpha() < 1) out += attribute(name + "-opacity", format(colour.alpha()));
            return out;
        }

        // gradient_id gives a gradient fill's id in the <defs>.
        template<typename GradientId>
        std::string paint_attributes(const appearance &look, GradientId gradient_id) {
            std::string out;
            if (look.fill().visible()) {
                if (look.fill().gradient()) out += attribute("fill", "url(#" + gradient_id(*look.fill().gradient()) + ")");
                else out += colour_attributes("fill", look.fill().colour());
                if (look.fill().rule() == fill_rule::even_odd) out += attribute("fill-rule", "evenodd");
            } else {
                out += attribute("fill", "none");
            }
            if (look.stroke().visible()) {
                out += colour_attributes("stroke", look.stroke().colour());
                out += attribute("stroke-width", format(look.stroke().width()));
            }
            return out;
        }

        // One shape as an element, with extra (its paint and clip) on it.
        std::string element_of(const shape &held, const std::string &extra) {
            return std::visit([&]<typename S>(const S &each) -> std::string {
                if constexpr (std::same_as<S, rect>) {
                    return "<rect" + attribute("x", format(each.left())) + attribute("y", format(each.top())) + attribute("width", format(each.width())) +
                           attribute("height", format(each.height())) + extra + "/>";
                } else if constexpr (std::same_as<S, rounded_rect>) {
                    const rect box = each.rect();
                    return "<rect" + attribute("x", format(box.left())) + attribute("y", format(box.top())) + attribute("width", format(box.width())) +
                           attribute("height", format(box.height())) + attribute("rx", format(each.radius())) + attribute("ry", format(each.radius())) + extra + "/>";
                } else if constexpr (std::same_as<S, rotated_rect>) {
                    const point c = each.center();
                    return "<rect" + attribute("x", format(c.x() - each.width() / 2)) + attribute("y", format(c.y() - each.height() / 2)) +
                           attribute("width", format(each.width())) + attribute("height", format(each.height())) +
                           attribute("transform", "rotate(" + format(each.angle()) + " " + format(c) + ")") + extra + "/>";
                } else if constexpr (std::same_as<S, polygon>) {
                    std::string points;
                    for (const auto &corner: each) points += (points.empty() ? "" : " ") + format(corner.x()) + "," + format(corner.y());
                    return "<polygon" + attribute("points", points) + extra + "/>";
                } else if constexpr (std::same_as<S, circle>) {
                    return "<circle" + attribute("cx", format(each.center().x())) + attribute("cy", format(each.center().y())) +
                           attribute("r", format(each.radius())) + extra + "/>";
                } else if constexpr (std::same_as<S, line>) {
                    return "<line" + attribute("x1", format(each.from().x())) + attribute("y1", format(each.from().y())) + attribute("x2", format(each.to().x())) +
                           attribute("y2", format(each.to().y())) + extra + "/>";
                } else if constexpr (std::same_as<S, path>) {
                    return "<path" + attribute("d", path_d(each)) + extra + "/>";
                } else {
                    std::string inside;
                    for (const auto &item: each) inside += element_of(item, "");
                    return "<g" + extra + ">" + inside + "</g>";
                }
            }, held.value());
        }
    }

    drawing drawing::from_svg(const std::string_view svg) {
        std::optional<xml::document> document;
        try {
            document = xml::document::parse(svg);
        } catch (const xml::error &mistake) {
            throw std::runtime_error(std::string{"sc::graphics::drawing: not SVG ("} + mistake.what() + ")");
        }
        const auto root = document->root();
        if (!root.is("svg")) throw std::runtime_error("sc::graphics::drawing: not SVG (the root isn't <svg>)");
        drawing result;
        reader{result}.read(root);
        return result;
    }

    drawing drawing::load_svg(const std::filesystem::path &file) {
        std::ifstream in{file, std::ios::binary};
        if (!in) throw std::runtime_error("sc::graphics::drawing: can't read " + file.string());
        const std::string text{std::istreambuf_iterator<char>{in}, {}};
        return from_svg(text);
    }

    std::string drawing::to_svg() const {
        sc::size frame = page_;
        if (frame.area() <= 0) {
            const rect covered = bounds();
            frame = {std::max(0.0, covered.right()), std::max(0.0, covered.bottom())};
        }
        std::vector<path> clips; // each written once, as clip1, clip2, ...
        const auto clip_attribute = [&](const std::optional<path> &clip) -> std::string {
            if (!clip) return {};
            auto found = std::find(clips.begin(), clips.end(), *clip);
            if (found == clips.end()) found = clips.insert(clips.end(), *clip);
            return attribute("clip-path", "url(#clip" + std::to_string(found - clips.begin() + 1) + ")");
        };
        std::vector<sc::graphics::gradient> gradients; // each written once, as gradient1, ...
        const auto gradient_id = [&](const sc::graphics::gradient &gradient) {
            auto found = std::find(gradients.begin(), gradients.end(), gradient);
            if (found == gradients.end()) found = gradients.insert(gradients.end(), gradient);
            return "gradient" + std::to_string(found - gradients.begin() + 1);
        };
        std::string body;
        // Each item as an element; an inset's items inside a <g> of its placement (in a <g> of its
        // clip, which is in the outer coordinates), written again for every inset: from_svg()
        // reads a group back as its shapes.
        std::function<void(const std::vector<item> &, const std::string &)> write_items = [&](const std::vector<item> &items, const std::string &indent) {
            for (const auto &item: items) {
                if (const auto *shared = std::get_if<inset>(&item)) {
                    if (!shared->picture) continue;
                    const auto &m = shared->placement;
                    const std::string clipped = clip_attribute(shared->clip);
                    if (!clipped.empty()) body += indent + "<g" + clipped + ">\n";
                    body += indent + "<g" + attribute("transform", "matrix(" + format(m.a()) + " " + format(m.b()) + " " + format(m.c()) + " " + format(m.d()) + " " +
                                                                       format(m.e()) + " " + format(m.f()) + ")") + ">\n";
                    write_items(shared->picture->items(), indent + "  ");
                    body += indent + "</g>\n";
                    if (!clipped.empty()) body += indent + "</g>\n";
                } else if (const auto *shape = std::get_if<drawable>(&item)) {
                    body += indent + element_of(shape->shape, paint_attributes(shape->appearance, gradient_id) + clip_attribute(shape->clip)) + "\n";
                } else if (const auto *image = std::get_if<figure>(&item)) {
                    const auto &m = image->placement;
                    body += indent + "<image" + attribute("width", "1") + attribute("height", "1") + attribute("preserveAspectRatio", "none") +
                            attribute("transform", "matrix(" + format(m.a()) + " " + format(m.b()) + " " + format(m.c()) + " " + format(m.d()) + " " +
                                                   format(m.e()) + " " + format(m.f()) + ")") +
                            clip_attribute(image->clip) + attribute("href", image->bitmap.data_uri()) + "/>\n";
                } else {
                    const auto &text = std::get<label>(item);
                    const auto &spec = text.text.font;
                    body += indent + "<text" + attribute("x", format(text.text.position.x())) + attribute("y", format(text.text.position.y())) +
                            attribute("font-family", escaped(spec.family)) + attribute("font-size", format(spec.size)) +
                            (spec.weight != 400 ? attribute("font-weight", std::to_string(spec.weight)) : "") +
                            (spec.italic ? attribute("font-style", "italic") : "") + colour_attributes("fill", text.fill.colour()) +
                            clip_attribute(text.clip) + ">" + escaped(text.text.content) + "</text>\n";
                }
            }
        };
        write_items(items_, "  ");
        std::string out = "<svg xmlns=\"http://www.w3.org/2000/svg\"" + attribute("width", format(frame.width())) +
                          attribute("height", format(frame.height())) + attribute("viewBox", "0 0 " + format(frame.width()) + " " + format(frame.height())) + ">\n";
        if (!clips.empty() || !gradients.empty()) {
            out += "  <defs>\n";
            for (std::size_t i = 0; i < clips.size(); ++i)
                out += "    <clipPath id=\"clip" + std::to_string(i + 1) + "\"><path" + attribute("d", path_d(clips[i])) + "/></clipPath>\n";
            for (std::size_t i = 0; i < gradients.size(); ++i) {
                const auto &gradient = gradients[i];
                const std::string kind = gradient.linear() ? "linearGradient" : "radialGradient";
                out += "    <" + kind + " id=\"gradient" + std::to_string(i + 1) + "\"" + attribute("gradientUnits", "userSpaceOnUse");
                if (const auto *line = gradient.linear()) {
                    out += attribute("x1", format(line->from().x())) + attribute("y1", format(line->from().y())) + attribute("x2", format(line->to().x())) +
                           attribute("y2", format(line->to().y()));
                } else {
                    const auto &round = *gradient.radial();
                    out += attribute("cx", format(round.centre().x())) + attribute("cy", format(round.centre().y())) + attribute("r", format(round.radius()));
                    if (round.focus() != round.centre()) out += attribute("fx", format(round.focus().x())) + attribute("fy", format(round.focus().y()));
                    if (round.focus_radius() > 0) out += attribute("fr", format(round.focus_radius()));
                    if (const auto &m = round.placement(); m != transform{})
                        out += attribute("gradientTransform", "matrix(" + format(m.a()) + " " + format(m.b()) + " " + format(m.c()) + " " + format(m.d()) + " " +
                                                                  format(m.e()) + " " + format(m.f()) + ")");
                }
                out += ">";
                for (const auto &stop: gradient.stops()) {
                    out += "<stop" + attribute("offset", format(stop.offset)) + attribute("stop-color", stop.colour.to_hex());
                    if (stop.colour.alpha() < 1) out += attribute("stop-opacity", format(stop.colour.alpha()));
                    out += "/>";
                }
                out += "</" + kind + ">\n";
            }
            out += "  </defs>\n";
        }
        return out + body + "</svg>\n";
    }

    void drawing::save_svg(const std::filesystem::path &file) const {
        std::ofstream out{file, std::ios::binary};
        if (!out) throw std::runtime_error("sc::graphics::drawing: can't write " + file.string());
        out << to_svg();
        if (!out) throw std::runtime_error("sc::graphics::drawing: writing " + file.string() + " failed");
    }
}
