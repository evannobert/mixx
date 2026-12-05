#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace mixxdsp {
// Causal, pitch-synchronous delay splicing. No FFT frame or lookahead queue.
// A splice changes read position by one input period, crossfading both taps.
// The two channels always share read positions and weights.
class LivePitch {
public:
    void prepare(double rate) {
        sampleRate=rate;base=std::max(2,(int)std::ceil(rate*0.002));
        ring.assign((size_t)std::ceil(rate*0.10)+16,{});
        write=fade=0;fadeLength=1;delay=nextDelay=base;active=0;
    }
    int latency()const{return base;}
    double maximumDelay()const{return base+sampleRate/65.0+sampleRate*0.016;}
    std::array<float,2> process(float l,float r,double hz,double ratio,bool enabled) {
        ring[(size_t)write]={l,r};
        ratio=std::clamp(ratio,0.125,8.0);
        const double period=sampleRate/std::clamp(hz,65.0,1100.0);
        const int crossfade=std::max(8,(int)std::min(sampleRate*0.002,period*0.2));
        // Leave enough history for the faster tap for the entire splice.
        const double lower=base+std::max(0.0,ratio-1)*(crossfade+2);
        if(!fade&&(delay<lower||delay>lower+period)) {
            nextDelay=delay+(delay<lower?period:-period);
            // Abrupt changes of input register can require several periods.
            while(nextDelay<lower)nextDelay+=period;
            while(nextDelay>lower+period)nextDelay-=period;
            fadeLength=crossfade;fade=1;
        }
        auto wet=read(delay);const auto dry=read(base);
        if(fade) {
            const float weight=(float)(0.5-0.5*std::cos(3.141592653589793*(fade-1)/fadeLength));
            const auto other=read(nextDelay);
            for(int c=0;c<2;++c)wet[c]+=(other[c]-wet[c])*weight;
            nextDelay+=1-ratio;
            if(++fade>fadeLength){delay=nextDelay;fade=0;}else delay+=1-ratio;
        }else delay+=1-ratio;
        const float step=(float)(1.0/(sampleRate*0.003));
        active=std::clamp(active+(enabled?step:-step),0.0f,1.0f);
        if(active==0){delay=base;fade=0;}
        for(int c=0;c<2;++c)wet[c]=dry[c]+(wet[c]-dry[c])*active;
        write=(write+1)%(int)ring.size();
        return wet;
    }
private:
    double sampleRate=44100,delay=0,nextDelay=0;
    int base=0,write=0,fade=0,fadeLength=1;
    float active=0;
    std::vector<std::array<float,2>> ring;
    std::array<float,2> read(double distance)const {
        distance=std::clamp(distance,1.0,(double)ring.size()-3);
        double position=write-distance;if(position<0)position+=ring.size();
        const int i=(int)position;const float f=(float)(position-i);
        const auto&a=ring[(size_t)i];const auto&b=ring[(size_t)(i+1)%ring.size()];
        return {a[0]+f*(b[0]-a[0]),a[1]+f*(b[1]-a[1])};
    }
};
}
