#pragma once
#include "../../../third_party/signalsmith/signalsmith-stretch.h"
#include "LivePitch.h"
#include <array>
#include <vector>
#include <cmath>
#include <algorithm>

namespace mixxdsp {
// Live monitoring uses causal period splicing; Studio retains spectral formants.
// Detector acquisition time and audio buffering are deliberately independent.
class AutoPitch {
public:
    void prepare(double rate,bool studio=false) {
        sampleRate=rate;decimation=std::max(1,(int)(rate/16000));detectorRate=rate/decimation;detectorWindow=std::max(128,(int)(detectorRate*0.012));detectorHop=std::max(24,(int)(detectorRate*0.003));
        live.prepare(rate);modeMix=studio?1:0;liveDry.assign((size_t)live.latency()+1,{});liveDryIndex=0;
        // Keep the Studio engine primed so changing modes does not create a gap.
        shifter.presetDefault(2,(float)rate,false);
        latencySamples=shifter.inputLatency()+shifter.outputLatency();
        dry.assign((size_t)latencySamples+1,{});dryIndex=0;
        history.fill(0);write=filled=decimateCount=hop=0;sum=dc=low=0;
        correction=frequency=confidence=targetNote=-1;correction=0;gainSmooth=1;mixSmooth=1;heldNote=-1;detuneSmooth=0;
    }
    int latency(bool studio=false)const{return studio?latencySamples:live.latency();}
    int maximumLatency()const{return latencySamples;}
    float pitch()const{return frequency;}
    float cents()const{return correction*100;}
    float target()const{return targetNote;}
    float certainty()const{return confidence;}
    template<class Params> void process(float* left,float* right,int count,const Params& p) {
        constexpr int chunk=128;
        const float smoothing=1-std::exp(-1.0f/(float)(sampleRate*0.01));
        const float outputGain=std::pow(10.0f,p[3]/20);
        const float gender=p.size()>25?std::clamp((float)p[25],0.5f,2.0f):1.0f;
        const float a4Ref=p.size()>26?std::clamp((float)p[26],415.0f,465.0f):440.0f;
        const float lowestHz=p.size()>27?std::clamp((float)p[27],55.0f,240.0f):60.0f;
        for(int at=0;at<count;at+=chunk) {
            const int n=std::min(chunk,count-at);
            for(int i=0;i<n;++i) {
                const float l=std::isfinite(left[at+i])?left[at+i]:0;
                const float r=std::isfinite(right[at+i])?right[at+i]:0;
                input[0][i]=l;input[1][i]=r;
                feed(std::abs(l)>=std::abs(r)?l:r,lowestHz);
                float wanted=0;
                if(frequency>0) {
                    const float note=69+12*std::log2(frequency/a4Ref);
                    float nearest=-1,distance=100;
                    for(int midi=(int)std::floor(note)-12;midi<=(int)std::ceil(note)+12;++midi) {
                        const int pc=(midi%12+12)%12,relative=(pc-(int)p[4]+12)%12;
                        const bool inScale=p[5]<0.5f||(p[5]<1.5f?
                            (relative==0||relative==2||relative==4||relative==5||relative==7||relative==9||relative==11):
                            (relative==0||relative==2||relative==3||relative==5||relative==7||relative==8||relative==10));
                        if(inScale&&p[10+pc]>=0.5f&&std::abs(midi-note)<distance) {distance=std::abs(midi-note);nearest=(float)midi;}
                    }
                    if(p[22]>=0.5f&&heldNote>=0)nearest=heldNote;
                    else heldNote=nearest;
                    targetNote=nearest;
                    if(nearest>=0)wanted=std::clamp((nearest-note)*p[7]*0.01f,-12.0f,12.0f);
                }else targetNote=-1;
                const float human=p[8]*0.01f;
                if(std::abs(wanted)<0.15f)wanted*=1-human;
                const float ms=std::max(1.0f,p[6])+(std::abs(wanted-correction)<0.35f?human*180:0);
                correction+=(wanted-correction)*(1-std::exp(-1.0f/(float)(sampleRate*ms*0.001)));
                detuneSmooth+=(p[24]*.01f-detuneSmooth)*smoothing;
                const float transpose=std::clamp(correction+p[0]+detuneSmooth,-36.0f,36.0f);
                const auto v=live.process(l,r,frequency>0?frequency:200,std::pow(2.0,transpose/12.0),
                    std::abs(p[0]+detuneSmooth)>0.001f||(frequency>0&&targetNote>=0&&p[7]>0&&std::abs(correction)>0.001f));
                liveOutput[0][i]=v[0];liveOutput[1][i]=v[1];
                liveDry[liveDryIndex]={l,r};const auto d=liveDry[(liveDryIndex+1)%liveDry.size()];
                immediate[0][i]=d[0];immediate[1][i]=d[1];liveDryIndex=(liveDryIndex+1)%liveDry.size();
                dry[dryIndex]={l,r};const auto delayedValue=dry[(dryIndex+1)%dry.size()];
                delayed[0][i]=delayedValue[0];delayed[1][i]=delayedValue[1];dryIndex=(dryIndex+1)%dry.size();
            }
            shifter.setTransposeSemitones(correction+p[0]+detuneSmooth);
            shifter.setFormantFactor(gender,p[9]>=0.5f);
            const float* in[]={input[0].data(),input[1].data()};float* out[]={output[0].data(),output[1].data()};
            shifter.process(in,n,out,n);
            for(int i=0;i<n;++i) {
                gainSmooth+=(outputGain-gainSmooth)*smoothing;
                mixSmooth+=(std::clamp(p[2]*0.01f,0.0f,1.0f)-mixSmooth)*smoothing;
                modeMix=std::clamp(modeMix+(p[23]>=0.5f?1.0f:-1.0f)/(float)(sampleRate*0.02),0.0f,1.0f);
                for(int c=0;c<2;++c) {
                    const float liveValue=immediate[c][i]+(liveOutput[c][i]-immediate[c][i])*mixSmooth;
                    const float studioValue=delayed[c][i]+(output[c][i]-delayed[c][i])*mixSmooth;
                    const float v=(liveValue+(studioValue-liveValue)*modeMix)*gainSmooth;
                    (c?right:left)[at+i]=std::isfinite(v)?v:0;
                }
            }
        }
    }

private:
    LivePitch live;
    float modeMix=0,detuneSmooth=0;size_t liveDryIndex=0;
    std::vector<std::array<float,2>> liveDry;
    std::array<std::array<float,128>,2> liveOutput{},immediate{};
    signalsmith::stretch::SignalsmithStretch<float> shifter{42};
    double sampleRate=44100,detectorRate=7350;
    int detectorWindow=192,detectorHop=48;
    int decimation=6,decimateCount=0,hop=0,write=0,filled=0,latencySamples=0;
    float sum=0,dc=0,low=0,correction=0,frequency=-1,confidence=0,targetNote=-1,heldNote=-1,gainSmooth=1,mixSmooth=1;
    size_t dryIndex=0;
    std::array<float,2048> history{};
    std::array<float,512> difference{};
    std::array<std::array<float,128>,2> input{},output{},delayed{};
    std::vector<std::array<float,2>> dry;
    void feed(float x,float lowestHz=60.0f) {
        dc+=0.002f*(x-dc);low+=0.35f*(x-dc-low);sum+=low;
        if(++decimateCount<decimation)return;
        history[write]=sum/decimation;sum=0;decimateCount=0;write=(write+1)%history.size();filled=std::min(filled+1,(int)history.size());
        if(++hop<detectorHop)return;hop=0;
        if(filled<detectorWindow+32)return;
        const auto read=[&](int offset){return history[(write+history.size()-1-offset)%history.size()];};
        double energy=0;for(int i=0;i<detectorWindow;++i)energy+=read(i)*read(i);
        if(energy/detectorWindow<0.000003){frequency=-1;confidence=0;return;}
        const int first=std::max(2,(int)(detectorRate/1200)),last=std::min({510,(int)std::ceil(detectorRate/std::max(40.0f,lowestHz)),filled-detectorWindow-1});
        double running=0;difference[0]=1;
        for(int lag=1;lag<=last;++lag) {
            double d=0;for(int i=0;i<detectorWindow;++i){const float v=read(i)-read(i+lag);d+=v*v;}
            running+=d;difference[lag]=running>1e-14?(float)(d*lag/running):1;
        }
        int best=-1;
        for(int lag=first;lag<last;++lag)if(difference[lag]<0.18f) {
            while(lag+1<last&&difference[lag+1]<difference[lag])++lag;best=lag;break;
        }
        if(best<0){frequency=-1;confidence=0;return;}
        const float a=difference[best-1],b=difference[best],c=difference[best+1],den=a-2*b+c;
        const float offset=std::abs(den)>1e-9f?std::clamp(0.5f*(a-c)/den,-0.5f,0.5f):0;
        frequency=(float)(detectorRate/(best+offset));confidence=1-b;
    }
};
}
