#pragma once

namespace nexora::night {

// How much of each colour is left on the screen, from 0 to 1.
struct Light {
    double red, green, blue;
};

constexpr double noon = 6500;

// The colour of a white page at this temperature, compared with daylight.
Light light(double kelvin);

struct Hours {
    int from = 21 * 60, to = 7 * 60;
};

// The temperature wanted at this time, in seconds since midnight. It changes
// little by little during half an hour. The same hour twice means all day.
double warmth(int second, const Hours &hours, double night);

// How long nothing changes, in seconds: the program sleeps until then.
int calm(int second, const Hours &hours);

}
