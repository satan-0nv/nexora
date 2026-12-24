#include "night/light.hpp"

#include <algorithm>
#include <cmath>

namespace nexora::night {

namespace {

constexpr int day = 24 * 3600, half_hour = 30 * 60;

// White, as a hot metal shines at this temperature (Kim and others, 2002), then
// turned into the three colours of a screen (sRGB).
Light raw(double kelvin)
{
    const double t = std::clamp(kelvin, 1700.0, 25000.0), k = 1000 / t;
    const double x = t <= 4000 ? ((-0.2661239 * k - 0.2343589) * k + 0.8776956) * k + 0.179910 : ((-3.0258469 * k + 2.1070379) * k + 0.2226347) * k + 0.240390;
    const double y = t <= 2222 ? ((-1.1063814 * x - 1.34811020) * x + 2.18555832) * x - 0.20219683
        : t <= 4000 ? ((-0.9549476 * x - 1.37418593) * x + 2.09137015) * x - 0.16748867
                    : ((3.0817580 * x - 5.87338670) * x + 3.75112997) * x - 0.37001483;
    const double X = x / y, Z = (1 - x - y) / y;
    return {3.2404542 * X - 1.5371385 - 0.4985314 * Z, -0.9692660 * X + 1.8760108 + 0.0415560 * Z, 0.0556434 * X - 0.2040259 + 1.0572252 * Z};
}

int length(const Hours &hours) { return ((hours.to - hours.from) * 60 % day + day) % day; }
int since(int second, const Hours &hours) { return ((second - hours.from * 60) % day + day) % day; }

}

Light light(double kelvin)
{
    const Light now = raw(kelvin), white = raw(noon);
    const double red = std::max(0.0, now.red / white.red), green = std::max(0.0, now.green / white.green), blue = std::max(0.0, now.blue / white.blue);
    const double most = std::max({red, green, blue});
    // Screens do not answer in a straight line: twice the number is far more than
    // twice the light.
    const auto part = [&](double value) { return std::pow(value / most, 1 / 2.2); };
    return {part(red), part(green), part(blue)};
}

double warmth(int second, const Hours &hours, double night)
{
    const int whole = length(hours), passed = since(second, hours);
    if (whole == 0) return night;
    if (passed >= whole) return noon;
    const double edge = std::min(half_hour, whole / 2);
    const double much = std::min({1.0, passed / edge, (whole - passed) / edge});
    return noon + (night - noon) * much;
}

int calm(int second, const Hours &hours)
{
    const int whole = length(hours), passed = since(second, hours);
    if (whole == 0) return day;
    if (passed >= whole) return day - passed;
    const int edge = std::min(half_hour, whole / 2);
    if (passed >= edge && passed < whole - edge) return whole - edge - passed;
    return 0;
}

}
