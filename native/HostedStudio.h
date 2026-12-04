#pragma once
#include "Chain.h"
namespace vstools {
class HostedStudio {
public:
    virtual ~HostedStudio() = default;
    virtual var run(const var&) = 0;
    virtual void prepare(int block, double rate) = 0;
    virtual AudioPlayHead* render(AudioBuffer<float>&, MidiBuffer&, AudioPlayHead* host) = 0;
    virtual void release() = 0;
    virtual void closeViews() = 0;
};
std::unique_ptr<HostedStudio> makeHostedStudio(Chain&);
}
