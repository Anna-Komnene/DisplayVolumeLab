// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "Recovery.h"
#include "Receiver.h"
#include <cassert>
#include <cstdio>
int main(){
    using namespace link04;
    BufferRecovery<2> history;
    assert(!history.useFallback("A", 128, 0));
    history.underrun("A", 0);
    history.underrun("A", 40000);
    assert(history.useFallback("A", 128, 59999));
    assert(!history.useFallback("A", 128, 60000));
    assert(!history.useFallback("B", 128, 1000));
    history.underrun("B", 50000);
    uint64_t now = 60000;
    for (uint64_t delay : {120000, 240000, 300000, 300000}) {
        history.underrun("A", now);
        assert(!history.useFallback("A", 0, now));
        assert(!history.useFallback("A", 256, now));
        now += delay;
        assert(history.useFallback("A", 128, now - 1));
        assert(!history.useFallback("A", 128, now));
    }
    now += 900000;
    history.underrun("A", now);
    history.underrun("C", now + 1);
    assert(history.useFallback("A", 128, now + 2));
    assert(!history.useFallback("A", 128, now + 60000));
    assert(history.useFallback("C", 128, now + 60000));
    history.underrun("B", now + 2);
    assert(!history.useFallback("A", 128, now + 3));
    assert(history.useFallback("B", 128, now + 3));
    assert(history.useFallback("C", 128, now + 3));
    ReserveRecovery policy;
    uint64_t done=0;
    auto op=[&](unsigned dry,bool ready=true,unsigned size=256){
        return policy.observe(dry,done+=4096,true,ready,size,size,size);
    };
    for(int i=0;i<60;++i)assert(!op(1,true,128));
    for(int i=0;i<24;++i)assert(!op(2));
    assert(!op(2,false));
    for(int i=0;i<24;++i)assert(!op(2));
    assert(!policy.observe(2,done,true,true,256,256,256));
    for(int i=0;i<24;++i)assert(!op(2));
    assert(op(2));
    for(int i=0;i<200;++i)assert(!op(3));
    Channel storage{};
    receiver::shared=&storage;
    for(bool silent:{false,true}) {
        receiver::reset();
        storage.advance(storage.write.load());
        storage.running=1;
        storage.protect=true;
        std::array<float,512> a{},out{};
        float value=0;
        auto write=[&](){
            for(unsigned i=0;i<256;++i){
                float x=silent?0:std::sin(value+=.073f)*.1f;
                a[2*i]=x;a[2*i+1]=-x;
            }
            storage.store(a.data(),256);
        };
        write();
        for(int i=0;i<800;++i){
            write();
            if(i==500)storage.protect=false;
            storage.time=AudioGetCurrentHostTime()-AudioConvertNanosToHostTime(4400000);
            assert(receiver::FetchFrames(out.data(),256)==256);
            for(unsigned f=0;f<256;f++)assert(std::abs(out[2*f]+out[2*f+1])<1.e-6f);
            if(i==450)assert(storage.queued()==256);
        }
        assert(storage.queued()<32&&storage.dry==0&&storage.dropped==0);
    }
    puts("PASS stable 256 release, jitter guard, one attempt, 128 exclusion, silence and stereo.");
}
