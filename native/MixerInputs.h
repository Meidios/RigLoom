#pragma once
#include <set>

namespace vstools {
// Compile the solo groups once per graph. Keep every wire and its original fader value.
class MixerInputs {
    std::set<String> soloBuses;
public:
    explicit MixerInputs(const Array<var>& routes) {
        for (const auto& route : routes)
            if ((bool)route["solo"] && (!route.hasProperty("key") || route["key"] == var("mix")))
                soloBuses.insert(route["to"].toString());
    }
    bool audible(const var& route) const {
        return !(bool)route["mute"] && ((bool)route["solo"] || !soloBuses.count(route["to"].toString()));
    }
};
}
