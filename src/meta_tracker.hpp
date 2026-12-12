#pragma once
#include "math.hpp"

struct MetaSessionFlags {
    bool present=false, mounted=false, visible=false;
    bool displayLost=false, shouldQuit=false;
    bool orientationTracked=false, positionTracked=false;
};

// Tracking-only native Meta Link session. Runtime remains installed by Meta;
// no Meta runtime DLL is distributed with the prototype.
class MetaTracker {
public:
    MetaTracker();
    ~MetaTracker();
    MetaTracker(const MetaTracker&)=delete;
    MetaTracker& operator=(const MetaTracker&)=delete;
    bool Connect();
    bool Sample(HeadPose& out);
    void Disconnect();
    int ErrorCode() const;
    const char* ErrorText() const;
    bool Connected() const;
    const MetaSessionFlags& Flags() const;
private:
    struct Impl;
    Impl* impl_;
};
