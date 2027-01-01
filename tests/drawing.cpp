// sc::graphics::drawing: reading and writing SVG, bounds, transforms and flips, recording, and what throws.
#include <sc/graphics/drawing.h>

#include <sc/core/base64.h>

#include "sc_test.h"

#include <cmath>
#include <numbers>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <memory>
#include <variant>

namespace {
    const sc::graphics::drawable &shape_at(const sc::graphics::drawing &picture, const std::size_t i) { return std::get<sc::graphics::drawable>(picture.items().at(i)); }

    template<typename T>
    bool holds(const sc::graphics::drawable &item) { return std::holds_alternative<T>(item.shape.value()); }

    bool near(const sc::rect &r, const double left, const double top, const double width, const double height, const double tolerance = 1e-9) {
        return std::abs(r.left() - left) < tolerance && std::abs(r.top() - top) < tolerance && std::abs(r.width() - width) < tolerance &&
               std::abs(r.height() - height) < tolerance;
    }
}

int main() {
    SECTION("Shapes keep their kind, with their paint");
    {
        const auto picture = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="320" height="200">)svg"
                                                   R"svg(<rect width="320" height="200" rx="16" fill="#2a6f97"/>)svg"
                                                   R"svg(<circle cx="160" cy="100" r="70" fill="#f4d35e"/>)svg"
                                                   R"svg(<path d="M120 130 Q160 170 200 130" stroke="#2a6f97" stroke-width="8" fill="none"/></svg>)svg");
        CHECK_EQ(picture.page().width(), 320.0);
        CHECK_EQ(picture.page().height(), 200.0);
        CHECK_EQ(picture.size(), std::size_t{3});
        const auto &background = shape_at(picture, 0);
        CHECK(holds<sc::rounded_rect>(background));
        CHECK(background.appearance.fill().colour() == sc::color::from_hex("#2a6f97"));
        CHECK(!background.appearance.stroke().visible());
        CHECK(near(background.bounds(), 0, 0, 320, 200));
        CHECK(holds<sc::circle>(shape_at(picture, 1)));
        CHECK(near(shape_at(picture, 1).bounds(), 90, 30, 140, 140));
        const auto &smile = shape_at(picture, 2);
        CHECK(holds<sc::path>(smile));
        CHECK(!smile.appearance.fill().visible());
        CHECK_EQ(smile.appearance.stroke().width(), 8.0);
        CHECK_NEAR(smile.bounds().bottom(), 150.0, 1e-9); // the curve's lowest point, exactly
    }

    SECTION("The other shapes, style=\"...\", opacity and fill-rule");
    {
        const auto picture = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">)svg"
            R"svg(<line x1="0" y1="0" x2="10" y2="10" stroke="red"/>)svg"
            R"svg(<polyline points="0,0 10,0 10,10" fill="none" stroke="blue"/>)svg"
            R"svg(<polygon points="0,0 10,0 5,8" style="fill: green; stroke: black; stroke-width: 2"/>)svg"
            R"svg(<ellipse cx="50" cy="50" rx="20" ry="10" fill="black" fill-opacity="0.5"/>)svg"
            R"svg(<path fill-rule="evenodd" d="M0 0 H10 V10 H0 Z M3 3 V7 H7 V3 Z" opacity="0.5" fill="#000"/>)svg"
            R"svg(<path d="M10 50 a40 40 0 0 1 80 0" fill="none" stroke="#000"/>)svg"
            R"svg(<rect width="5" height="5" fill="none"/></svg>)svg"); // paints nothing: left out
        CHECK_EQ(picture.size(), std::size_t{6});
        CHECK(holds<sc::line>(shape_at(picture, 0)));
        CHECK(shape_at(picture, 0).appearance.stroke().colour() == sc::color::Red);
        CHECK(!shape_at(picture, 0).appearance.fill().visible()); // a line has no inside
        CHECK(holds<sc::path>(shape_at(picture, 1)));             // a polyline is open
        CHECK(holds<sc::polygon>(shape_at(picture, 2)));
        CHECK(shape_at(picture, 2).appearance.fill().colour() == sc::color{"green"});
        CHECK_EQ(shape_at(picture, 2).appearance.stroke().width(), 2.0);
        CHECK(near(shape_at(picture, 3).bounds(), 30, 40, 40, 20, 1e-6)); // the ellipse
        CHECK_NEAR(shape_at(picture, 3).appearance.fill().colour().alpha(), 0.5, 1e-12);
        CHECK(shape_at(picture, 4).appearance.fill().rule() == sc::graphics::fill_rule::even_odd);
        CHECK_NEAR(shape_at(picture, 4).appearance.fill().colour().alpha(), 0.5, 1e-12);
        CHECK(near(shape_at(picture, 5).bounds(), 10, 10, 80, 40, 1e-6)); // a half circle arc: its top at 50 - 40
    }

    SECTION("viewBox, transforms, <use> and nested groups");
    {
        const auto picture = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" viewBox="100 100 50 20">)svg"
            R"svg(<defs><rect id="dot" width="2" height="2"/></defs>)svg"
            R"svg(<g transform="translate(10,5)"><rect x="100" y="100" width="10" height="10" fill="#000000"/></g>)svg"
            R"svg(<g transform="rotate(90 100 100)"><rect x="100" y="100" width="10" height="4"/></g>)svg"
            R"svg(<g transform="rotate(30 100 100)"><rect x="100" y="100" width="10" height="4"/></g>)svg"
            R"svg(<use xlink:href="#dot" x="120" y="110" fill="red"/></svg>)svg");
        CHECK_EQ(picture.page().width(), 50.0);
        CHECK_EQ(picture.page().height(), 20.0);
        CHECK_EQ(picture.size(), std::size_t{4});
        CHECK(near(shape_at(picture, 0).bounds(), 10, 5, 10, 10)); // the viewBox at the origin, then translated
        CHECK(holds<sc::rect>(shape_at(picture, 1)));              // a quarter turn: still a rect
        CHECK(near(shape_at(picture, 1).bounds(), -4, 0, 4, 10));
        CHECK(holds<sc::rotated_rect>(shape_at(picture, 2)));
        CHECK_NEAR(std::get<sc::rotated_rect>(shape_at(picture, 2).shape.value()).angle(), 30.0, 1e-9);
        CHECK(holds<sc::rect>(shape_at(picture, 3)));
        CHECK(near(shape_at(picture, 3).bounds(), 20, 10, 2, 2));
        CHECK(shape_at(picture, 3).appearance.fill().colour() == sc::color::Red);
    }

    SECTION("A viewBox fitted into the width and height, in their units");
    {
        const auto scaled = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="200px" height="100" viewBox="0 0 20 10">)svg"
                                                  R"svg(<rect x="1" y="1" width="2" height="2"/></svg>)svg");
        CHECK(scaled.page() == (sc::size{200, 100}));
        CHECK(near(shape_at(scaled, 0).bounds(), 10, 10, 20, 20)); // ten times the viewBox
        const auto wider = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="300" height="100" viewBox="0 0 20 10">)svg"
                                                 R"svg(<rect width="20" height="10"/></svg>)svg");
        CHECK(near(shape_at(wider, 0).bounds(), 50, 0, 200, 100)); // evenly, centred
        const auto inches = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="1in" viewBox="0 0 10 5"/>)svg");
        CHECK(inches.page() == (sc::size{96, 48})); // the height in proportion
    }

    SECTION("Percentages are of the viewport: the viewBox, else the width and height");
    {
        // A QR code's light square, as sc-qrencode wrote it until 1.3.1: the whole viewBox, not 100 units.
        const auto square = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 29 29">)svg"
                                                  R"svg(<rect width="100%" height="100%" fill="#fff"/></svg>)svg");
        CHECK(near(shape_at(square, 0).bounds(), 0, 0, 29, 29));
        const auto sized = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="200" height="100">)svg"
                                                 R"svg(<rect x="10%" y="50%" width="25%" height="20%"/><line x1="0" y1="0" x2="50%" y2="100%" stroke="#000"/>)svg"
                                                 R"svg(<circle cx="50%" cy="50%" r="10%"/></svg>)svg");
        CHECK(near(shape_at(sized, 0).bounds(), 20, 50, 50, 20));
        CHECK(near(shape_at(sized, 1).bounds(), 0, 0, 100, 100));
        const double r = 0.1 * std::sqrt((200.0 * 200 + 100 * 100) / 2); // of the diagonal over √2
        CHECK(near(shape_at(sized, 2).bounds(), 100 - r, 50 - r, 2 * r, 2 * r, 1e-6));
        // An inner <svg> is a viewport of its own: its viewBox, or its width and height.
        const auto inner = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="200" height="100">)svg"
                                                 R"svg(<svg x="20" width="50%" height="50%"><rect width="100%" height="100%"/></svg></svg>)svg");
        CHECK(near(shape_at(inner, 0).bounds(), 20, 0, 100, 50));
    }

    SECTION("Clip paths");
    {
        const auto disc = sc::graphics::drawing::from_svg(R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">)svg"
                                                R"svg(<defs><clipPath id="round"><circle cx="50" cy="50" r="45"/></clipPath></defs>)svg"
                                                R"svg(<rect clip-path="url(#round)" width="100" height="50" fill="#e9c46a"/></svg>)svg");
        const auto &clip = shape_at(disc, 0).clip;
        CHECK(clip.has_value());
        if (clip) CHECK(near(clip->bounds(), 5, 5, 90, 90, 1e-9)); // where the circle was drawn
        CHECK(near(shape_at(disc, 0).bounds(), 5, 5, 90, 45, 1e-9)); // the rect within the clip
    }

    SECTION("A mask is read as a clip of its shapes, through <use> and groups");
    {
        const auto badge = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="100" height="40">)svg"
            R"svg(<defs><rect id="shape" x="10" y="10" width="20" height="20"/></defs>)svg"
            R"svg(<mask id="m" fill="white"><g transform="translate(5,0)"><use xlink:href="#shape"/></g></mask>)svg"
            R"svg(<g mask="url(#m)"><rect width="100" height="40" fill="black"/></g></svg>)svg");
        CHECK_EQ(badge.size(), std::size_t{1});
        CHECK(shape_at(badge, 0).clip.has_value());
        CHECK(near(shape_at(badge, 0).bounds(), 15, 10, 20, 20)); // the full rect, within the mask's shape
    }

    SECTION("Linear gradients: in the box or in user space, through gradientTransform, stops by href");
    {
        const auto picture = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="200" height="100">)svg"
            R"svg(<defs><linearGradient id="g"><stop offset="0" stop-color="red"/><stop offset="100%" stop-color="blue"/></linearGradient>)svg"
            R"svg(<linearGradient id="vertical" xlink:href="#g" x2="0" y2="1"/>)svg"
            R"svg(<linearGradient id="user" xlink:href="#g" gradientUnits="userSpaceOnUse" x2="1" gradientTransform="matrix(0 -50 50 0 0 100)"/></defs>)svg"
            R"svg(<rect x="100" width="100" height="50" fill="url(#g)"/>)svg"
            R"svg(<rect y="50" width="100" height="50" fill="url(#vertical)"/>)svg"
            R"svg(<rect width="50" height="100" fill="url(#user)" fill-opacity="0.5"/></svg>)svg");
        CHECK_EQ(picture.size(), std::size_t{3});
        const auto &box = shape_at(picture, 0).appearance.fill().gradient();
        CHECK(box.has_value());
        if (box) { // across the rect, left to right
            CHECK_NEAR(box->linear()->offset_of({100, 25}), 0.0, 1e-9);
            CHECK_NEAR(box->linear()->offset_of({200, 0}), 1.0, 1e-9);
            CHECK(box->colour_at(0) == sc::color::Red);
        }
        const auto &down = shape_at(picture, 1).appearance.fill().gradient();
        CHECK(down.has_value());
        if (down) { // the stops from #g, top to bottom of its rect
            CHECK_EQ(down->stops().size(), std::size_t{2});
            CHECK_NEAR(down->linear()->offset_of({30, 50}), 0.0, 1e-9);
            CHECK_NEAR(down->linear()->offset_of({70, 100}), 1.0, 1e-9);
        }
        const auto &user = shape_at(picture, 2).appearance.fill().gradient();
        CHECK(user.has_value());
        if (user) { // (0..1, 0) through matrix(0 -50 50 0 0 100): from y = 100 up to y = 50
            CHECK_NEAR(user->linear()->offset_of({10, 100}), 0.0, 1e-9);
            CHECK_NEAR(user->linear()->offset_of({40, 50}), 1.0, 1e-9);
            CHECK_NEAR(user->stops().front().colour.alpha(), 0.5, 1e-12); // fill-opacity on its stops
        }

        // Written back and read again: the same gradients, in user space.
        const auto back = sc::graphics::drawing::from_svg(picture.to_svg());
        for (std::size_t i = 0; i < 3; ++i) {
            const auto &a = shape_at(picture, i).appearance.fill().gradient(), &b = shape_at(back, i).appearance.fill().gradient();
            CHECK(b.has_value());
            if (a && b) for (const sc::point p: {sc::point{0, 0}, sc::point{150, 75}}) CHECK_NEAR(b->linear()->offset_of(p), a->linear()->offset_of(p), 1e-6);
        }

        // Flipped with the drawing: the colours stay on their parts of the shape.
        auto flipped = picture;
        flipped.flip_horizontal();
        const auto &mirrored = shape_at(flipped, 0).appearance.fill().gradient();
        if (mirrored) CHECK_NEAR(mirrored->linear()->offset_of({100, 25}), 0.0, 1e-9); // the rect is now at 0..100, red at its right
        if (mirrored) CHECK_NEAR(mirrored->linear()->offset_of({0, 25}), 1.0, 1e-9);
    }

    SECTION("Radial gradients from SVG: on the bounding box (an ellipse there), in user space, a focus");
    {
        const auto picture = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="300" height="100"><defs>)svg"
            R"svg(<radialGradient id="r"><stop offset="0" stop-color="white"/><stop offset="1" stop-color="#003366"/></radialGradient>)svg"
            R"svg(<radialGradient id="u" href="#r" gradientUnits="userSpaceOnUse" cx="250" cy="50" r="40" fx="230" fy="50"/></defs>)svg"
            R"svg(<rect width="200" height="100" fill="url(#r)"/><circle cx="250" cy="50" r="40" fill="url(#u)"/></svg>)svg");
        CHECK_EQ(picture.size(), std::size_t{2});
        const auto &box = shape_at(picture, 0).appearance.fill().gradient();
        CHECK(box && box->radial());
        if (box && box->radial()) { // centred in the 200 by 100 box, reaching its edges: an ellipse
            CHECK_NEAR(box->radial()->offset_of({100, 50}).value_or(-1), 0.0, 1e-9);
            CHECK_NEAR(box->radial()->offset_of({200, 50}).value_or(-1), 1.0, 1e-9);
            CHECK_NEAR(box->radial()->offset_of({100, 100}).value_or(-1), 1.0, 1e-9);
            CHECK(box->colour_at(sc::point{100, 50}) == sc::color::White);
        }
        const auto &user = shape_at(picture, 1).appearance.fill().gradient();
        CHECK(user && user->radial());
        if (user && user->radial()) { // the stops from #r, the focus 20 left of the centre
            CHECK_EQ(user->stops().size(), std::size_t{2});
            CHECK_NEAR(user->radial()->offset_of({230, 50}).value_or(-1), 0.0, 1e-9);
            CHECK_NEAR(user->radial()->offset_of({290, 50}).value_or(-1), 1.0, 1e-9);
        }

        // Written back and read again: the same gradients.
        const auto back = sc::graphics::drawing::from_svg(picture.to_svg());
        for (std::size_t i = 0; i < 2; ++i) {
            const auto &a = shape_at(picture, i).appearance.fill().gradient(), &b = shape_at(back, i).appearance.fill().gradient();
            CHECK(b && b->radial());
            if (a && b && b->radial())
                for (const sc::point p: {sc::point{120, 60}, sc::point{240, 40}}) CHECK_NEAR(b->radial()->offset_of(p).value_or(-1), a->radial()->offset_of(p).value_or(-1), 1e-6);
        }
    }

    SECTION("Text: a label with its font and fill");
    {
        const auto picture = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="200" height="100">)svg"
            R"svg(<text x="10" y="40" font-family="'DejaVu Sans', sans-serif" font-size="20" font-weight="bold" fill="navy">)svg"
            R"svg(Hello <tspan font-style="italic">there</tspan></text>)svg"
            R"svg(<g transform="scale(2)"><text x="5" y="30" style="font-size: 10px">Twice</text></g></svg>)svg");
        CHECK_EQ(picture.size(), std::size_t{2});
        const auto &hello = std::get<sc::graphics::label>(picture.items().at(0));
        CHECK_EQ(hello.text.content, std::string{"Hello there"});
        CHECK_EQ(hello.text.font.family, std::string{"DejaVu Sans"});
        CHECK_EQ(hello.text.font.size, 20.0);
        CHECK_EQ(hello.text.font.weight, 700);
        CHECK(hello.fill.colour() == sc::color{"navy"});
        CHECK(hello.text.position == (sc::point{10, 40}));
        CHECK_LT(0.0, hello.bounds().width());
        CHECK_LT(hello.bounds().top(), 40.0); // the glyphs rise above the baseline
        const auto &twice = std::get<sc::graphics::label>(picture.items().at(1));
        CHECK_EQ(twice.text.font.size, 20.0); // scaled with its group
        CHECK(twice.text.position == (sc::point{10, 60}));
    }

    SECTION("Turned text: a drawing of its own placed through the transform, its glyphs turned");
    {
        const auto picture = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="200" height="200">)svg"
            R"svg(<text x="10" y="40" font-size="20" fill="navy" transform="rotate(90 10 40)">Made up</text>)svg"
            R"svg(<g transform="scale(-1, 1) translate(-200, 0)"><text x="20" y="100">Mirrored</text></g>)svg"
            R"svg(<text x="100" y="150" text-anchor="middle" transform="skewX(-20)">Skewed</text>)svg"
            R"svg(<text x="5" y="190" transform="translate(3, 0) scale(1.5)">Upright</text></svg>)svg");
        CHECK_EQ(picture.size(), std::size_t{4});
        const auto placed = [&](const std::size_t at) { return std::get_if<sc::graphics::inset>(&picture.items().at(at)); };
        const auto *turned = placed(0);
        CHECK(turned != nullptr);
        if (turned) {
            CHECK_EQ(turned->picture->size(), std::size_t{1});
            const auto &words = std::get<sc::graphics::label>(turned->picture->items().at(0));
            CHECK_EQ(words.text.content, std::string{"Made up"});
            CHECK_EQ(words.text.font.size, 20.0); // as written: the placement turns it
            CHECK(words.fill.colour() == sc::color{"navy"});
            // Its baseline starts where the SVG puts it and runs down the page.
            const auto start = turned->placement.apply(words.text.position);
            const auto along = turned->placement.apply(sc::point{words.text.position.x() + 1, words.text.position.y()});
            CHECK_NEAR(start.x(), 10.0, 1e-9);
            CHECK_NEAR(start.y(), 40.0, 1e-9);
            CHECK_NEAR(along.x() - start.x(), 0.0, 1e-9);
            CHECK_NEAR(along.y() - start.y(), 1.0, 1e-9);
            // Its whole box inside its page: nothing cut off.
            const auto box = words.bounds();
            CHECK(box.left() > 0 && box.top() > 0 && box.right() < turned->picture->page().width() && box.bottom() < turned->picture->page().height());
        }
        const auto *mirrored = placed(1);
        CHECK(mirrored != nullptr);
        if (mirrored) {
            const auto &words = std::get<sc::graphics::label>(mirrored->picture->items().at(0));
            const auto start = mirrored->placement.apply(words.text.position);
            CHECK_NEAR(start.x(), 180.0, 1e-9);
            CHECK_NEAR(start.y(), 100.0, 1e-9);
            CHECK_LT(mirrored->placement.a(), 0.0);
        }
        const auto *skewed = placed(2);
        CHECK(skewed != nullptr);
        if (skewed) {
            // Anchored in its own coordinates: its middle at x = 100 before the skew.
            const auto &words = std::get<sc::graphics::label>(skewed->picture->items().at(0));
            const auto box = words.bounds();
            const auto middle = skewed->placement.apply(sc::point{(box.left() + box.right()) / 2, words.text.position.y()});
            CHECK_NEAR(middle.x(), 100.0 - 150.0 * std::tan(20 * std::numbers::pi / 180), 1e-6);
        }
        // Upright and evenly scaled text stays a label where it lands, its size scaled.
        const auto *upright = std::get_if<sc::graphics::label>(&picture.items().at(3));
        CHECK(upright != nullptr);
        if (upright) {
            CHECK_EQ(upright->text.font.size, 24.0);
            CHECK(upright->text.position == (sc::point{10.5, 285}));
        }
        // Written as SVG and read back, it stays turned.
        const auto back = sc::graphics::drawing::from_svg(picture.to_svg());
        CHECK(std::holds_alternative<sc::graphics::inset>(back.items().at(0)));
    }

    SECTION("Text along a path: each character on it, turned to its direction, characters past its end left out");
    {
        const auto picture = sc::graphics::drawing::from_svg(
            R"svg(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="300" height="300"><defs>)svg"
            R"svg(<path id="flat" d="M 10 50 H 290"/><path id="down" d="M 20 80 V 280"/>)svg"
            R"svg(<path id="round" d="M 100 200 A 50 50 0 0 1 200 200"/><path id="short" d="M 10 290 H 40"/></defs>)svg"
            R"svg(<text font-size="20" fill="navy"><textPath href="#flat">Made up</textPath></text>)svg"
            R"svg(<text font-size="20"><textPath xlink:href="#down" startOffset="50%" text-anchor="middle">Down</textPath></text>)svg"
            R"svg(<text font-size="10"><textPath href="#round" startOffset="50%" text-anchor="middle">Around the arc</textPath></text>)svg"
            R"svg(<text font-size="20"><textPath href="#short">Far too long</textPath></text></svg>)svg");
        std::vector<const sc::graphics::label *> upright;
        std::vector<const sc::graphics::inset *> turned;
        for (const auto &item: picture.items()) {
            if (const auto *words = std::get_if<sc::graphics::label>(&item)) upright.push_back(words);
            if (const auto *inset = std::get_if<sc::graphics::inset>(&item)) turned.push_back(inset);
        }
        // Along the flat line: six letters (the space isn't drawn), upright, on its baseline, in
        // order and as far apart as the text's own advances.
        std::string flat;
        for (const auto *words: upright)
            if (words->text.position.y() == 50) flat += words->text.content;
        CHECK_EQ(flat, std::string{"Madeup"});
        if (upright.size() >= 2) {
            CHECK_NEAR(upright[0]->text.position.x(), 10.0, 1e-6);
            CHECK(upright[0]->fill.colour() == sc::color{"navy"});
            const double first = sc::graphics::label{sc::graphics::text{"M", {0, 0}, upright[0]->text.font}}.bounds().width();
            const double both = sc::graphics::label{sc::graphics::text{"Ma", {0, 0}, upright[0]->text.font}}.bounds().width();
            CHECK_NEAR(upright[1]->text.position.x() - upright[0]->text.position.x(), first, 1e-6);
            CHECK(both > first);
        }
        // Down the vertical line, centred on its middle: turned a quarter clockwise, the letters'
        // baselines running down at x = 20, the word's middle at y = 180.
        std::vector<sc::point> down;
        for (const auto *inset: turned) {
            const auto &words = std::get<sc::graphics::label>(inset->picture->items().at(0));
            const auto start = inset->placement.apply(words.text.position);
            const auto along = inset->placement.apply(sc::point{words.text.position.x() + 1, words.text.position.y()});
            if (std::abs(start.x() - 20) < 1e-6) {
                CHECK_NEAR(along.y() - start.y(), 1.0, 1e-6);
                down.push_back(start);
            }
        }
        CHECK_EQ(down.size(), std::size_t{4});
        if (down.size() == 4) {
            const double width = sc::graphics::label{sc::graphics::text{"Down", {0, 0}, sc::graphics::font{"sans-serif", 20}}}.bounds().width();
            CHECK_NEAR(down.front().y(), 180 - width / 2, 0.1);
        }
        // Around the arc: each letter's middle on the circle, the letters turning with it.
        std::size_t on_arc = 0;
        double lowest = 360, highest = -360;
        for (const auto *inset: turned) {
            const auto &words = std::get<sc::graphics::label>(inset->picture->items().at(0));
            if (words.text.font.size != 10) continue;
            const double advance = words.bounds().width();
            const auto middle = inset->placement.apply(sc::point{words.text.position.x() + advance / 2, words.text.position.y()});
            CHECK_NEAR(std::hypot(middle.x() - 150, middle.y() - 200), 50.0, 0.05);
            const double degrees = std::atan2(inset->placement.b(), inset->placement.a()) * 180 / std::numbers::pi;
            lowest = std::min(lowest, degrees);
            highest = std::max(highest, degrees);
            ++on_arc;
        }
        CHECK_LT(5u, on_arc);
        CHECK_LT(lowest, -30.0); // climbing at the start, falling at the end
        CHECK_LT(30.0, highest);
        // On a 30-unit line only the first letters fit.
        std::string fits;
        for (const auto *words: upright)
            if (words->text.position.y() == 290) fits += words->text.content;
        CHECK(!fits.empty() && fits.size() < 4 && std::string{"Far"}.starts_with(fits));
    }

    SECTION("Writing SVG and reading it back");
    {
        sc::graphics::drawing picture{{200, 100}};
        picture.add(sc::rect{10, 10, 50, 20}, {sc::graphics::stroke{sc::color::Black, 2}, sc::color{"gold"}});
        picture.add(sc::rounded_rect{sc::rect{70, 10, 50, 20}, 5}, sc::graphics::appearance::filled(sc::color{0, 0, 1, 0.5}));
        picture.add(sc::rotated_rect{{150, 25}, {40, 10}, 20});
        picture.add(sc::circle{{30, 70}, 15}, sc::graphics::appearance::filled(sc::graphics::fill{sc::color::Red, sc::graphics::fill_rule::even_odd}));
        picture.add(sc::line{{0, 99}, {200, 99}}, sc::color::Green);
        picture.add(sc::polygon{{100, 60}, {120, 90}, {80, 90}});
        sc::path wave;
        wave.move_to({130, 60}).cubic_to({140, 50}, {150, 70}, {160, 60});
        picture.add(wave, sc::color::Blue, sc::path{}.move_to({0, 0}).line_to({200, 0}).line_to({200, 100}).close());
        picture.add(sc::graphics::text{"A & B <c>", {10, 50}, {"serif", 12, 400, true}}, sc::color::Black);
        const auto svg = picture.to_svg();
        CHECK(svg.find("A &amp; B &lt;c&gt;") != std::string::npos);
        CHECK(svg.find("<clipPath id=\"clip1\">") != std::string::npos);

        const auto back = sc::graphics::drawing::from_svg(svg);
        CHECK(back.page() == picture.page());
        CHECK_EQ(back.size(), picture.size());
        for (std::size_t i = 0; i < 7; ++i) {
            const auto &mine = shape_at(picture, i), &read = shape_at(back, i);
            CHECK_EQ(read.shape.value().index(), mine.shape.value().index()); // the same kind
            CHECK(near(read.bounds(), mine.bounds().left(), mine.bounds().top(), mine.bounds().width(), mine.bounds().height(), 1e-6));
            CHECK(read.appearance.fill() == mine.appearance.fill());
            CHECK(read.appearance.stroke() == mine.appearance.stroke());
        }
        CHECK(shape_at(back, 6).clip.has_value());
        CHECK(std::get<sc::graphics::label>(back.items().at(7)) == std::get<sc::graphics::label>(picture.items().at(7)));

        const auto file = std::filesystem::temp_directory_path() / "sc-graphics-drawing.svg";
        picture.save_svg(file);
        CHECK_EQ(sc::graphics::drawing::load_svg(file).size(), picture.size());
        std::filesystem::remove(file);
    }

    SECTION("Bounds, transforms and flipping across the page");
    {
        sc::graphics::drawing page{{595, 842}};
        CHECK(near(page.bounds(), 0, 0, 0, 0));
        page.add(sc::rect{50, 50, 100, 40}, sc::graphics::stroke{sc::color::Black, 2});
        page.add(sc::circle{{300, 80}, 20});
        CHECK(near(page.bounds(), 50, 50, 270, 50));
        page.flip_horizontal(); // across the page: the rect to the right margin
        CHECK(holds<sc::rect>(shape_at(page, 0)));
        CHECK(near(shape_at(page, 0).bounds(), 445, 50, 100, 40));
        CHECK(near(shape_at(page, 1).bounds(), 275, 60, 40, 40));
        page.apply(sc::transform::scale(0.5));
        CHECK_EQ(shape_at(page, 0).appearance.stroke().width(), 1.0); // outlines scale with it
        CHECK(page.page() == (sc::size{595, 842}));                     // the page stays

        sc::graphics::drawing words{{200, 100}};
        words.add(sc::graphics::text{"left", {10, 50}, {"sans-serif", 10}});
        const auto before = std::get<sc::graphics::label>(words.items()[0]).bounds();
        words.flip_horizontal();
        const auto after = std::get<sc::graphics::label>(words.items()[0]).bounds();
        CHECK_NEAR(after.right(), 200 - before.left(), 1e-6); // its box mirrored; the text itself reads the same way
        CHECK_NEAR(after.width(), before.width(), 1e-6);
        words.apply(sc::transform::scale(2));
        CHECK_EQ(std::get<sc::graphics::label>(words.items()[0]).text.font.size, 20.0);
    }

    SECTION("Drawing on a drawing records it");
    {
        sc::graphics::drawing record{{100, 100}};
        record.draw(sc::rect{10, 10, 20, 20}, sc::color::Red); // recorded as the canvas paints it: a polygon
        record.draw(sc::circle{{50, 50}, 5});
        record.draw(sc::graphics::text{"hi", {10, 90}});
        CHECK_EQ(record.size(), std::size_t{3});
        CHECK(holds<sc::polygon>(shape_at(record, 0)));
        CHECK(holds<sc::circle>(shape_at(record, 1)));
        CHECK(std::holds_alternative<sc::graphics::label>(record.items()[2]));
        CHECK_LT(0.0, record.text_width(sc::graphics::text{"hi"}));

        sc::graphics::drawing copy;
        copy.draw(record); // replayed at its own coordinates
        CHECK_EQ(copy.size(), record.size());
        sc::graphics::drawing fitted;
        fitted.draw(record, sc::rect{0, 0, 50, 50}); // half the size
        CHECK(near(shape_at(fitted, 0).bounds(), 5, 5, 10, 10, 1e-9));
    }

    SECTION("Figures: raster images placed, moved and written as SVG");
    {
        const sc::graphics::bitmap dots{sc::base64::decode("iVBORw0KGgoAAAANSUhEUgAAAAMAAAACCAIAAAASFvFNAAAAEUlEQVR4nGP4z8DAgMAgyAAAO9gF+4ea2nQAAAAASUVORK5CYII=")};
        sc::graphics::drawing picture{{100, 100}};
        picture.draw(dots, sc::rect{10, 20, 30, 40}); // recorded as a figure
        CHECK_EQ(picture.size(), std::size_t{1});
        CHECK(std::holds_alternative<sc::graphics::figure>(picture.items()[0]));
        CHECK(near(picture.bounds(), 10, 20, 30, 40, 1e-9));
        picture.flip_horizontal(); // its corners mirrored across the page
        CHECK(near(picture.bounds(), 60, 20, 30, 40, 1e-9));
        const auto back = sc::graphics::drawing::from_svg(picture.to_svg());
        CHECK(back == picture);

        // An <image>'s data: URI, fitted into its box (xMidYMid meet) or stretched ("none").
        const auto read = sc::graphics::drawing::from_svg(R"(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100">)"
                                                R"(<image x="0" y="0" width="60" height="60" href=")" + dots.data_uri() + R"("/>)"
                                                R"(<image x="0" y="0" width="60" height="60" preserveAspectRatio="none" href=")" + dots.data_uri() + R"("/>)"
                                                R"(<image href="not-there.png"/></svg>)");
        CHECK_EQ(read.size(), std::size_t{2});
        CHECK(near(std::get<sc::graphics::figure>(read.items()[0]).bounds(), 0, 10, 60, 40, 1e-9));
        CHECK(near(std::get<sc::graphics::figure>(read.items()[1]).bounds(), 0, 0, 60, 60, 1e-9));
    }

    SECTION("<use> of a <symbol>: its viewBox fitted into the use's width and height");
    {
        const auto picture = sc::graphics::drawing::from_svg(
                R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="200" height="100"><symbol id="s" viewBox="0 0 100 100">)svg"
                R"svg(<circle cx="50" cy="50" r="40"/></symbol><use href="#s" x="10" y="10" width="50" height="80"/><use href="#s"/></svg>)svg");
        CHECK_EQ(picture.size(), std::size_t{2});
        CHECK(near(shape_at(picture, 0).bounds(), 15, 30, 40, 40, 1e-6)); // 0.5 a unit, centred in 50 x 80 at (10, 10)
        CHECK(near(shape_at(picture, 1).bounds(), 60, 10, 80, 80, 1e-6)); // the viewport's 200 x 100
    }

    SECTION("<style> sheets: rules of simple selectors, by specificity and order");
    {
        const auto picture = sc::graphics::drawing::from_svg(
                R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="100" height="100"><style>/* a comment { } */)svg"
                R"svg(.k{fill:none;stroke:#c00;stroke-width:3} rect { fill: blue } #special, .x.y { fill: #0a0 !important })svg"
                R"svg(@media print { rect { fill: yellow } } g rect { fill: red } .late { fill: #123456 } .late { fill: #654321 }</style>)svg"
                R"svg(<circle class="k" cx="50" cy="50" r="40"/>)svg"
                R"svg(<rect width="10" height="10"/>)svg"
                R"svg(<rect id="special" class="k" width="10" height="10"/>)svg"
                R"svg(<rect class="y  x" width="10" height="10"/>)svg"
                R"svg(<rect class="k" style="fill: #fff" width="10" height="10"/>)svg"
                R"svg(<circle class="late" fill="#000" cx="5" cy="5" r="5"/></svg>)svg");
        CHECK_EQ(picture.size(), std::size_t{6});
        const auto &ring = shape_at(picture, 0);
        CHECK(!ring.appearance.fill().visible());
        CHECK(ring.appearance.stroke().colour() == sc::color::from_hex("#cc0000"));
        CHECK_EQ(ring.appearance.stroke().width(), 3.0);
        CHECK(shape_at(picture, 1).appearance.fill().colour() == sc::color::from_hex("#0000ff")); // by type; the @media and "g rect" rules aren't read
        CHECK(shape_at(picture, 2).appearance.fill().colour() == sc::color::from_hex("#00aa00")); // the id beats the class
        CHECK(shape_at(picture, 2).appearance.stroke().colour() == sc::color::from_hex("#cc0000"));
        CHECK(shape_at(picture, 3).appearance.fill().colour() == sc::color::from_hex("#00aa00")); // both classes, in any order
        CHECK(shape_at(picture, 4).appearance.fill().colour() == sc::color::from_hex("#ffffff")); // style="..." wins
        CHECK(shape_at(picture, 5).appearance.fill().colour() == sc::color::from_hex("#654321")); // the later rule, over the attribute
    }

    SECTION("Insets: a shared drawing placed by reference");
    {
        auto badge = std::make_shared<sc::graphics::drawing>(sc::size{100, 50});
        badge->add(sc::rect{0, 0, 100, 50}, sc::graphics::appearance::filled(sc::color{"steelblue"}));
        badge->add(sc::graphics::text{"hi", {10, 30}, sc::graphics::font{"sans-serif", 12}}, sc::color::White);
        const std::shared_ptr<const sc::graphics::drawing> shared = badge;

        // Recorded by reference: one item for each use, all the same drawing.
        sc::graphics::drawing page{{400, 400}};
        page.draw(shared, sc::rect{0, 0, 200, 100});
        page.draw(shared, sc::rect{0, 200, 100, 100}); // fitted: 100 x 50, centred
        CHECK_EQ(page.size(), std::size_t{2});
        const auto &first = std::get<sc::graphics::inset>(page.items().at(0));
        const auto &second = std::get<sc::graphics::inset>(page.items().at(1));
        CHECK(first.picture == shared);
        CHECK(second.picture == shared);
        CHECK(near(first.bounds(), 0, 0, 200, 100));
        CHECK(near(second.bounds(), 0, 225, 100, 50));
        CHECK(near(page.bounds(), 0, 0, 200, 275));
        CHECK(!(first == second));

        // Drawn on another canvas: the same items as a copy fitted there.
        sc::graphics::drawing copied{{400, 400}};
        copied.draw(*shared, sc::rect{0, 0, 200, 100});
        copied.draw(*shared, sc::rect{0, 200, 100, 100});
        struct expanding final : sc::graphics::drawing {
            using drawing::drawing;
            void paint_drawing(const std::shared_ptr<const sc::graphics::drawing> &picture, const sc::transform &placement) override {
                canvas::paint_drawing(picture, placement);
            }
        } expanded{{400, 400}};
        expanded.draw(page);
        CHECK(static_cast<const sc::graphics::drawing &>(expanded) == copied);

        // Moved as a whole: the placement changes, the drawing stays shared.
        sc::graphics::drawing moved = page;
        moved.apply(sc::transform::translate(10, 20));
        const auto &shifted = std::get<sc::graphics::inset>(moved.items().at(0));
        CHECK(shifted.picture == shared);
        CHECK(near(shifted.bounds(), 10, 20, 200, 100));

        // Clipped while recording, the clip kept in the page's coordinates.
        sc::graphics::drawing clipped{{400, 400}};
        clipped.push_clip(sc::to_path(sc::rect{0, 0, 50, 50}));
        clipped.draw(shared, sc::rect{0, 0, 200, 100});
        clipped.pop_clip();
        CHECK(near(clipped.bounds(), 0, 0, 50, 50));

        // As SVG: the inset's items in a group of its placement, read back as the copy's.
        const auto back = sc::graphics::drawing::from_svg(page.to_svg());
        CHECK_EQ(back.size(), std::size_t{4});
        CHECK(near(std::get<sc::graphics::drawable>(back.items().at(2)).bounds(), 0, 225, 100, 50, 1e-6));
        const auto &words = std::get<sc::graphics::label>(back.items().at(3));
        CHECK_EQ(words.text.content, std::string{"hi"});
        CHECK(std::abs(words.text.font.size - 12) < 1e-6);
        CHECK(std::get<sc::graphics::drawable>(back.items().at(0)).appearance.fill().colour() == sc::color{"steelblue"});
    }

    SECTION("Files and mistakes");
    {
        const auto file = std::filesystem::temp_directory_path() / "sc-graphics-test.svg";
        std::ofstream{file} << R"(<svg xmlns="http://www.w3.org/2000/svg" width="4" height="4"><rect width="4" height="4"/></svg>)";
        CHECK_EQ(sc::graphics::drawing::load_svg(file).size(), size_t{1});
        std::filesystem::remove(file);
        CHECK_THROWS_AS(sc::graphics::drawing::load_svg(file), std::runtime_error);
        CHECK_THROWS_AS(sc::graphics::drawing::from_svg("not svg at all"), std::runtime_error);
        CHECK_THROWS_AS(sc::graphics::drawing::from_svg("<html></html>"), std::runtime_error);
    }

    TEST_SUMMARY();
}
