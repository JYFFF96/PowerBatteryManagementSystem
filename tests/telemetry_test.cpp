#include "../src/telemetry.h"
#include <cassert>
#include <iostream>

// Optional stdin: elapsed ms, decimal CAN ID and 8 decimal bytes per row
// from the December 14 TKB capture. No proprietary capture is required for unit tests.
int main(int argc,char **) {
    assert(tkbFid(0x1819a1a4,true,false,8)<0);
    assert(tkbFid(0x02568100,true,false,8)<0);
    assert(tkbFid(0x02058100,true,true,8)<0);
    assert(tkbFid(0x02058100,false,false,8)<0);
    assert(tkbFid(0x02058100,true,false,7)<0);
    assert(tkbFid(0x02478100,true,false,8)==71);
    Telemetry live;
    assert(live.status(0)==Telemetry::Waiting);
    for (int fid:{1,2,3,4,5,16,17,18,19,20,21,70,71}) live.receive(fid,0,24,12);
    assert(live.status(1999)==Telemetry::Online);
    assert(live.comparable(0));
    live.receive(1,1001,24,12);
    assert(!live.comparable(1001));
    assert(live.status(2000)==Telemetry::Partial);
    assert(live.fresh(3,2999) && !live.fresh(3,3000));
    assert(!live.fresh(5,2000));
    assert(live.status(4001)==Telemetry::Offline);
    FaultHistory h;
    assert(!h.change(0,0));
    assert(h.change(1,100) && !h.change(1,200));
    assert(h.change(3,300) && h.change(2,400) && h.since==100);
    assert(h.change(0,500) && h.since==-1);
    assert(h.change(3,600) && h.occurrences==2);
    if(argc==1) return 0;
    Telemetry replay;
    std::array<FaultHistory,faultCount> faults{};
    int accepted=0,other=0,events=0,checks=0,t,id,b[8],voltages[24]={},pack=0;
    while(std::cin>>t>>id) {
        for(int &value:b) std::cin>>value;
        assert(std::cin);
        int fid=tkbFid(id,true,false,8);
        if(fid<0) { ++other;continue; }
        ++accepted;
        replay.receive(fid,t,b[0],b[1]);
        if(fid==1) pack=(256*b[2]+b[3])*100;
        if(fid==2) assert(b[5]==31);
        if(fid==5) {
            for(int i=0;i<faultCount;++i) {
                auto field=faultFields[i];
                if(faults[i].change(field.level(b[field.byte]),t)) ++events;
            }
        }
        if(fid>=16 && fid<=21)
            for(int i=0;i<4;++i) voltages[(fid-16)*4+i]=256*b[2*i]+b[2*i+1];
        if(fid==21 && replay.comparable(t)) {
            int sum=0;
            for(int v:voltages) sum+=v;
            assert(sum-pack>=36 && sum-pack<=43);
            assert(voltages[18]==*std::min_element(voltages,voltages+24));
            ++checks;
        }
        if(t>=3000) assert(replay.status(t)==Telemetry::Online);
    }
    std::cout<<accepted<<" accepted, "<<other<<" other, "<<events<<" fault events, "<<checks<<" pack checks\n";
    assert(accepted==877 && other==123 && events==3 && checks==70);
    assert(faults[cellUnderVoltage].level==3 && faults[7].level==2 && faults[12].level==3);
}
