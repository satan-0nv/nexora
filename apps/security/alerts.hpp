#pragma once

#include "security/checks.hpp"

#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace nexora::security {

struct Alert {
    std::string id;
    Level level = Level::attention;
    std::string title, text;
    long long when = 0;
};

// Reads the journal line by line and says which ones deserve a word. The same
// rules serve for the live alerts and for the history.
class Watcher {
public:
    std::optional<Alert> see(const std::string &line);

private:
    std::deque<long long> refused_;
    std::map<std::string, long long> last_;

    bool again(const std::string &what, long long now, long long pause);
};

std::string alerts_to_text(const std::vector<Alert> &alerts);
std::vector<std::string> journal_command();

// These three belong to the person, not to the PC: no password, no root.
bool alerts_enabled();
void enable_alerts(bool yes);
bool journal_readable();

std::vector<Alert> past_alerts();
int watch_alerts();

}
