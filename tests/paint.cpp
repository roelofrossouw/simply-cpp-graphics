// sc::graphics::stroke, sc::graphics::fill and sc::graphics::appearance: what they hold, their defaults, colours converting to
// them, and when they paint nothing.
#include <sc/graphics/paint.h>

#include "sc_test.h"

int main() {
    SECTION("A stroke: black and 1 wide by default; a colour converts to one");
    {
        const sc::graphics::stroke plain;
        CHECK(plain.colour() == sc::color::Black);
        CHECK_EQ(plain.width(), 1.0);
        CHECK(plain.visible());
        const sc::graphics::stroke red = sc::color::Red;
        CHECK(red.colour() == sc::color::Red);
        CHECK_EQ(red.width(), 1.0);
        const sc::graphics::stroke hairline{sc::color::Blue, 0.25};
        CHECK_EQ(hairline.width(), 0.25);
        CHECK(hairline == (sc::graphics::stroke{sc::color::Blue, 0.25}));
        CHECK(hairline != red);
    }

    SECTION("A stroke that paints nothing");
    {
        CHECK(!sc::graphics::stroke::none().visible());
        CHECK(!(sc::graphics::stroke{sc::color::Transparent, 2}).visible());
        CHECK(!(sc::graphics::stroke{sc::color::Black, 0}).visible());
    }

    SECTION("A fill: none by default; a colour converts to one");
    {
        CHECK(!sc::graphics::fill{}.visible());
        CHECK(sc::graphics::fill{} == sc::graphics::fill::none());
        const sc::graphics::fill gold = sc::color{"gold"};
        CHECK(gold.visible());
        CHECK(gold.colour() == sc::color{"gold"});
        CHECK(!sc::graphics::fill{sc::color::Transparent}.visible());
    }

    SECTION("A fill's rule: nonzero unless it's given");
    {
        CHECK(sc::graphics::fill{sc::color::Red}.rule() == sc::graphics::fill_rule::nonzero);
        const sc::graphics::fill ring{sc::color::Red, sc::graphics::fill_rule::even_odd};
        CHECK(ring.rule() == sc::graphics::fill_rule::even_odd);
        CHECK(ring != sc::graphics::fill{sc::color::Red});
    }

    SECTION("An appearance: a black outline and no fill by default");
    {
        const sc::graphics::appearance plain;
        CHECK(plain.stroke() == sc::graphics::stroke{});
        CHECK(plain.fill() == sc::graphics::fill::none());
        CHECK(plain.visible());
    }

    SECTION("A colour or a stroke converts to an appearance: an outline only");
    {
        const sc::graphics::appearance red = sc::color::Red;
        CHECK(red.stroke() == (sc::graphics::stroke{sc::color::Red, 1}));
        CHECK(!red.fill().visible());
        const sc::graphics::appearance thick = sc::graphics::stroke{sc::color::Blue, 3};
        CHECK_EQ(thick.stroke().width(), 3.0);
        CHECK(!thick.fill().visible());
    }

    SECTION("Braces give a stroke and a fill; filled() and none()");
    {
        const sc::graphics::appearance both = {sc::color::Black, sc::color{"gold"}};
        CHECK(both.stroke() == (sc::graphics::stroke{sc::color::Black, 1}));
        CHECK(both.fill() == sc::graphics::fill{sc::color{"gold"}});
        const auto ring = sc::graphics::appearance::filled(sc::graphics::fill{sc::color::Red, sc::graphics::fill_rule::even_odd});
        CHECK(!ring.stroke().visible());
        CHECK(ring.fill().rule() == sc::graphics::fill_rule::even_odd);
        CHECK(ring.visible());
        CHECK(!sc::graphics::appearance::none().visible());
        CHECK(!(sc::graphics::appearance{sc::graphics::stroke::none(), sc::color::Transparent}).visible());
        CHECK(both != ring);
    }

    SECTION("Changing an appearance's stroke or fill");
    {
        sc::graphics::appearance look;
        look.fill(sc::color::Green);
        look.stroke(sc::graphics::stroke::none());
        CHECK(look == sc::graphics::appearance::filled(sc::color::Green));
    }

    SECTION("A linear gradient: offsets along it, colours between its stops");
    {
        const sc::graphics::linear_gradient across{{0, 0}, {100, 0}, {{1, sc::color::Blue}, {0, sc::color::Red}}}; // stops sorted
        CHECK(across.stops().front().colour == sc::color::Red);
        CHECK_NEAR(across.offset_of({50, 999}), 0.5, 1e-12); // the same all down a line across it
        CHECK_NEAR(across.offset_of({-50, 0}), -0.5, 1e-12);
        const auto middle = across.colour_at(0.5);
        CHECK_NEAR(middle.red(), 0.5, 1e-9);
        CHECK_NEAR(middle.blue(), 0.5, 1e-9);
        CHECK(across.colour_at(-1) == sc::color::Red); // past the ends, the end colours
        CHECK(across.colour_at(7) == sc::color::Blue);

        // Through a transform: what was at an offset is still there.
        const auto t = sc::transform::rotate(90).then(sc::transform::scale(2, 0.5)).then(sc::transform::translate(10, 20));
        const auto moved = across.transformed(t);
        for (const sc::point p: {sc::point{25, 7}, sc::point{80, -30}, sc::point{0, 0}})
            CHECK_NEAR(moved.offset_of(t.apply(p)), across.offset_of(p), 1e-9);

        const sc::graphics::fill fill = across; // a gradient converts to a fill
        CHECK(fill.gradient().has_value());
        CHECK(fill.visible());
        CHECK_NEAR(fill.colour().red(), 0.5, 1e-9); // its middle colour stands in
        CHECK(!(sc::graphics::fill{sc::graphics::linear_gradient{{0, 0}, {1, 0}, {{0, sc::color::Transparent}}}}).visible());
    }

    SECTION("A radial gradient: offsets between its circles, through its placement");
    {
        const sc::graphics::radial_gradient round{{50, 50}, 40, {{0, sc::color::White}, {1, sc::color::Blue}}};
        CHECK_NEAR(round.offset_of({50, 50}).value_or(-1), 0.0, 1e-9); // the centre
        CHECK_NEAR(round.offset_of({70, 50}).value_or(-1), 0.5, 1e-9);
        CHECK_NEAR(round.offset_of({50, 10}).value_or(-1), 1.0, 1e-9);
        CHECK_NEAR(round.offset_of({150, 50}).value_or(-1), 2.5, 1e-9); // past the end circle: the last colour
        const sc::graphics::fill filled = round;
        CHECK(filled.gradient() && filled.gradient()->radial());
        CHECK(filled.gradient()->colour_at(sc::point{150, 50}) == sc::color::Blue);
        CHECK(filled.gradient()->colour_at(sc::point{50, 50}) == sc::color::White);

        // A focus off the centre: 0 there, 1 on the end circle either side.
        const sc::graphics::radial_gradient lit{{0, 0}, 10, {5, 0}, 0, {{0, sc::color::White}, {1, sc::color::Black}}};
        CHECK_NEAR(lit.offset_of({5, 0}).value_or(-1), 0.0, 1e-9);
        CHECK_NEAR(lit.offset_of({10, 0}).value_or(-1), 1.0, 1e-9);
        CHECK_NEAR(lit.offset_of({-10, 0}).value_or(-1), 1.0, 1e-9);
        CHECK_NEAR(lit.offset_of({0, 0}).value_or(-1), 1.0 / 3, 1e-9); // on the circle at 1/3: centre 5 - 5t, radius 10t

        // Two circles apart (a cone): a point on two of its circles takes the later one (as PDF's
        // shadings do), and there's nothing outside the cone. (50, 15) is on the circle at 0.5
        // (centre 50, radius 15) and on the one at 10500 / 19800.
        const sc::graphics::radial_gradient cone{{100, 0}, 20, {0, 0}, 10, {{0, sc::color::Red}, {1, sc::color::Green}}};
        CHECK_NEAR(cone.offset_of({50, 15}).value_or(-1), 10500.0 / 19800, 1e-9);
        CHECK(!cone.offset_of({0, 50}).has_value());

        // Placed as an ellipse, 2 wide for 1 high, then moved.
        const auto oval = sc::graphics::radial_gradient{{0, 0}, 1, {{0, sc::color::White}, {1, sc::color::Black}}}
                              .transformed(sc::transform::scale(20, 10).then(sc::transform::translate(100, 100)));
        CHECK_NEAR(oval.offset_of({120, 100}).value_or(-1), 1.0, 1e-9);
        CHECK_NEAR(oval.offset_of({100, 105}).value_or(-1), 0.5, 1e-9);
        CHECK(sc::graphics::gradient{oval}.transformed(sc::transform{}) == sc::graphics::gradient{oval});
        CHECK(!(sc::graphics::fill{sc::graphics::radial_gradient{{0, 0}, 1, {{0, sc::color::Transparent}}}}).visible());
    }

    TEST_SUMMARY();
}
