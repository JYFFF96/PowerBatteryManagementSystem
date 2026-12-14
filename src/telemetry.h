#pragma once
#include <array>
#include <algorithm>
#include <cstdint>

inline int tkbFid(std::uint32_t id,bool extended,bool remote,int size) {
    if (!extended || remote || size!=8 || (id & 0xff00ffffu)!=0x02008100u) return -1;
    const int fid=(id>>16)&255;
    return ((fid>=1 && fid<=5) || (fid>=16 && fid<=63) || (fid>=70 && fid<=77)) ? fid : -1;
}

struct FaultField { int byte; int shift; const char *name; int level(int value) const { return (value >> shift) & 3; } };
inline constexpr FaultField faultFields[] = {
    {0,0,"电源过压"}, {0,2,"电源欠压"}, {0,4,"绝缘检测模块通讯故障"},
    {0,6,"绝缘电阻过低"}, {2,2,"单体过压"}, {2,4,"单体欠压"},
    {2,6,"总压过高"}, {3,0,"总压过低"}, {3,4,"高温"},
    {3,6,"低温"}, {4,0,"充电过流"}, {4,2,"放电过流"},
    {4,4,"SOC过低"}
};
inline constexpr int faultCount=sizeof(faultFields)/sizeof(faultFields[0]);
inline constexpr int cellUnderVoltage=5;

// Monotonic milliseconds. Only accepted TKB frames can refresh these slots.
struct Telemetry {
    using Time = std::int64_t;
    std::array<Time,256> seen;
    Time started = 0, last = -1;
    int cells = 0, probes = 0;
    explicit Telemetry(Time start = 0) : started(start) { seen.fill(-1); }
    static int timeout(int id) { return id == 3 || id == 4 ? 3000 : 2000; }
    bool fresh(int id, Time now) const {
        return seen[id] >= 0 && now - seen[id] < timeout(id);
    }
    void receive(int id, Time now, int count, int temps) {
        last = seen[id] = now;
        if (id == 1) {
            cells = std::clamp(count,0,192);
            probes = std::clamp(temps,0,64);
        }
    }
    enum Status { Waiting, Online, Partial, Offline };
    Status status(Time now) const {
        if (last < 0) return Waiting;
        if (now-last >= 3000) return Offline;
        bool waiting = false;
        for (int i=1;i<=0x4d;++i) {
            if (i>5 && !(i>=16 && (i-16)*4<cells) && !(i>=70 && (i-70)*8<probes)) continue;
            if (!fresh(i,now)) {
                if (seen[i]>=0 || now-started>=timeout(i)) return Partial;
                waiting = true;
            }
        }
        return waiting ? Waiting : Online;
    }
    bool comparable(Time now) const {
        if (cells!=24 || !fresh(1,now)) return false;
        Time lo=seen[1], hi=lo;
        for (int i=16;i<22;++i) {
            if (!fresh(i,now)) return false;
            lo=std::min(lo,seen[i]);
            hi=std::max(hi,seen[i]);
        }
        return hi-lo <= 1000;
    }
};

struct FaultHistory {
    int level = -1, occurrences = 0;
    Telemetry::Time since = -1;
    bool change(int next, Telemetry::Time now) {
        if (level==next) return false;
        const bool report = level>=0 || next>0;
        if (next && level<=0) { ++occurrences; since=now; }
        if (!next) since=-1;
        level=next;
        return report;
    }
};
