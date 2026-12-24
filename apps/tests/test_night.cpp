#include "night/light.hpp"

#include <cmath>
#include <iostream>
#include <string>

using namespace nexora::night;

static int failed = 0;

static void check(const std::string &name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

static bool near(double a, double b, double far) { return std::abs(a - b) <= far; }

int main()
{
    const Light day = light(noon), warm = light(4500), candle = light(2000);
    check("daylight changes nothing", near(day.red, 1, 1e-9) && near(day.green, 1, 1e-9) && near(day.blue, 1, 1e-9));
    check("4500 K looks like other night modes", near(warm.red, 1, 1e-9) && near(warm.green, 0.87, 0.03) && near(warm.blue, 0.73, 0.04));
    check("the text stays readable at the warmest", candle.red == 1 && candle.green > 0.45 && candle.blue >= 0 && candle.blue < 0.25);
    bool falls = true, valid = true;
    for (int kelvin = 6500; kelvin > 2000; kelvin -= 50) {
        const Light a = light(kelvin), b = light(kelvin - 50);
        falls = falls && b.blue <= a.blue && b.green <= a.green + 1e-4 && std::abs(a.green - b.green) < 0.03 && std::abs(a.blue - b.blue) < 0.03;
        valid = valid && b.red <= 1 && b.green <= 1 && b.blue >= 0;
    }
    check("warmer means less blue, without a jump", falls && valid);

    const Hours night {21 * 60, 7 * 60};
    const auto at = [&](int hour, int minute) { return warmth(hour * 3600 + minute * 60, night, 4500); };
    check("nothing in the afternoon", at(14, 0) == noon && at(20, 59) == noon && at(7, 0) == noon);
    check("warm in the night, before and after midnight", at(23, 0) == 4500 && at(0, 0) == 4500 && at(6, 30) == 4500);
    check("half of it after a quarter of an hour", near(at(21, 15), 5500, 1) && near(at(6, 45), 5500, 1));
    check("the same hour twice: all day", warmth(12 * 3600, {600, 600}, 3000) == 3000 && calm(12 * 3600, {600, 600}) > 3600);
    check("during the day too", warmth(13 * 3600, {12 * 60, 14 * 60}, 4000) == 4000 && warmth(15 * 3600, {12 * 60, 14 * 60}, 4000) == noon);
    check("a very short night has no hole", warmth(12 * 3600 + 600, {12 * 60, 12 * 60 + 20}, 4000) == 4000);

    bool same = true, moves = true;
    for (int second = 0; second < 86400; second += 97) {
        const int quiet = calm(second, night);
        moves = moves && quiet >= 0;
        if (quiet > 0) same = same && warmth((second + quiet - 1) % 86400, night, 4500) == warmth(second, night, 4500);
        else moves = moves && warmth(second, night, 4500) != warmth((second + 60) % 86400, night, 4500);
    }
    check("the program never sleeps through a change", same && moves);
    return failed ? 1 : 0;
}
