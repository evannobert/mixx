#pragma once
#include "SynthWaveforms.h"
#include <array>
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdint>

namespace mixxdsp {
// Original mixx subtractive synthesizer. No Surge code or assets.
// Fixed voice pool and delay storage allocated only by prepare().
class SynthEngine {
    static constexpr double tau=6.283185307179586;
    struct Voice {
        bool active=false,down=false;int note=60,channel=1,stage=0;
        uint64_t serial=0;double pitch=60,target=60,step=0;int glideLeft=0;double envelope=0,velocity=0,sub=0;
        double phase[2][3]{},fmPhase[3]{},ringPhase=0,s1[2]{},s2[2]{},last[2]{},tail[2]{},texturePhase=0,textureColour[2]{},dust[2]{};int fade=0;
    };
    std::array<Voice,16> voices{};
    std::array<bool,16> sustain{};
    std::array<double,16> bend{},wheel{};
    std::array<double,64> smooth{};
    struct Held {uint64_t order=0;double velocity=0;};
    std::array<std::array<Held,128>,16> held{};
    std::array<double,16> lastPitch{};
    std::array<bool,16> hasLast{};
    struct ArpKey {uint64_t order=0;double velocity=0;bool down=false;};
    struct Arp {std::array<ArpKey,128> keys{};double next=0,gate=0;uint64_t step=0;int note=-1,keyCount=0;};
    std::array<Arp,16> arps{};
    int arpMode=0,arpOctaves=1;bool latch=false;double arpBeat=.25,arpGate=.7,arpSwing=0,bpm=120;
    uint64_t keyOrder=0;uint32_t textureRng=0x593a21u,arpRng=0x781a9u;
    std::array<std::vector<std::array<double,2>>,4> space;
    std::array<size_t,4> spaceWrite{};double spaceDamp[4][2]{};
    bool wasPlaying=false;
    int mode=0;double glideMs=0,bendRange=2;bool always=false;
    std::vector<std::array<double,2>> delay;
    size_t write=0;uint64_t serial=0;uint32_t rng=0x19a57u;
    double rate=44100,lfo=0,textureMotion=0,waveMotion=0,slew=0;bool initialized=false;
    static double blep(double t,double dt) {
        if(t<dt){t/=dt;return t+t-t*t-1;}
        if(t>1-dt){t=(t-1)/dt;return t*t+t+t+1;}return 0;
    }
    static double wave(int type,double phase,double dt,double duty) {
        if(type==0)return std::sin(tau*phase);
        if(type==1)return 2/std::acos(-1.0)*std::asin(std::sin(tau*phase));
        if(type==2)return 2*phase-1-blep(phase,dt);
        double shifted=phase+1-duty;shifted-=std::floor(shifted);
        return (phase<duty?1:-1)-(2*duty-1)+blep(phase,dt)-blep(shifted,dt);
    }
    double noise(){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng/2147483648.0-1;}
    static double random(uint32_t& r){r^=r<<13;r^=r>>17;r^=r<<5;return r/2147483648.0-1;}
    static void setKey(Arp&a,int n,ArpKey key){a.keyCount+=(key.order!=0)-(a.keys[n].order!=0);a.keys[n]=key;}
    void releaseArp(int c){auto& a=arps[c];held[c]={};for(auto&v:voices)if(v.channel==c+1){v.down=false;v.stage=3;}a.note=-1;a.gate=0;}
    void arpTick(){
        if(!arpMode)return;
        for(int c=0;c<16;++c){auto&a=arps[c];
            if(!a.keyCount){if(a.note>=0)releaseArp(c);a.next=0;a.step=0;continue;}
            const double increment=bpm/(60*rate);
            if(a.note>=0&&(a.gate-=increment)<=0)releaseArp(c);
            if(a.next>1e-12){a.next-=increment;continue;}
            releaseArp(c);
            std::array<int,128> keys{};int count=0;for(int n=0;n<128;++n)if(a.keys[n].order)keys[count++]=n;
            if(arpMode==5)std::sort(keys.begin(),keys.begin()+count,[&](int x,int y){return a.keys[x].order<a.keys[y].order;});
            const int total=count*arpOctaves;int index=(int)(a.step%(uint64_t)total);
            if(arpMode==2)index=total-1-index;
            else if(arpMode==3&&total>1){const int cycle=2*total-2;index=(int)(a.step%(uint64_t)cycle);if(index>=total)index=cycle-index;}
            else if(arpMode==4)index=std::min(total-1,(int)((random(arpRng)+1)*.5*total));
            if(arpMode==6){for(int j=0;j<std::min(16,total);++j){int key=keys[j%count];voiceNoteOn(c+1,std::min(127,key+12*(j/count)),a.keys[key].velocity);}a.note=keys[0];}
            else{int key=keys[index%count];a.note=std::min(127,key+12*(index/count));voiceNoteOn(c+1,a.note,a.keys[key].velocity);}
            const double duration=arpBeat*(1+(a.step%2?-arpSwing:arpSwing));
            a.next+=duration-increment;a.gate=duration*arpGate;++a.step;
        }
    }
    void target(Voice&v,int note,bool glide){v.note=note;v.target=note;v.glideLeft=glide?(int)(rate*glideMs*.001):0;if(v.glideLeft>0)v.step=(v.target-v.pitch)/v.glideLeft;else v.pitch=v.target;}
public:
    template<class Params> void controls(const Params&p){
        const int next=std::clamp((int)std::round(p[25]),0,2);
        if(next!=mode){for(auto&v:voices)if(v.active){v.down=false;v.stage=3;}held={};sustain={};mode=next;}
        glideMs=std::clamp((double)p[26],0.0,2000.0);always=p[27]>=.5;bendRange=std::clamp((double)p[28],1.0,24.0);
        const int nextArp=std::clamp((int)std::round(p[48]),0,6);
        if(nextArp!=arpMode){for(int c=0;c<16;++c){auto keys=arps[c].keys;
            if(!arpMode)for(int n=0;n<128;++n)if(held[c][n].order){keys[n]={held[c][n].order,held[c][n].velocity,true};keyOrder=std::max(keyOrder,held[c][n].order);}
            releaseArp(c);arps[c]={};if(nextArp)for(int n=0;n<128;++n)setKey(arps[c],n,keys[n]);
            else for(int n=0;n<128;++n)if(keys[n].down)voiceNoteOn(c+1,n,keys[n].velocity);
        }arpMode=nextArp;}
        constexpr double beats[]={1,.5,1./3,.25,1./6,.125,1./12};
        arpBeat=beats[std::clamp((int)std::round(p[49]),0,6)];arpOctaves=std::clamp((int)std::round(p[50]),1,4);
        arpGate=std::clamp(p[51]*.01,.05,.95);arpSwing=std::clamp(p[52]*.01,0.,.45);
        const bool nextLatch=p[53]>=.5;if(latch&&!nextLatch)for(auto&a:arps)for(int n=0;n<128;++n)if(!a.keys[n].down)setKey(a,n,{});latch=nextLatch;
    }
    void transport(double tempo,bool playing){if(std::isfinite(tempo))bpm=std::clamp(tempo,20.,400.);if(arpMode&&wasPlaying&&!playing)for(int c=0;c<16;++c){releaseArp(c);arps[c]={};}wasPlaying=playing;}
    int arpNote(int channel=1)const{return arps[std::clamp(channel,1,16)-1].note;}
    uint64_t arpSteps(int channel=1)const{return arps[std::clamp(channel,1,16)-1].step;}
    double latestPitch()const{const Voice*latest=nullptr;for(const auto&v:voices)if(v.active&&(!latest||v.serial>latest->serial))latest=&v;return latest?latest->pitch:-1;}
    void prepare(double sr){(void)SynthWaveforms::library();rate=std::max(8000.0,sr);voices={};held={};hasLast={};lastPitch={};sustain={};bend={};wheel={};textureMotion=waveMotion=0;arps={};arpMode=0;latch=false;wasPlaying=false;bpm=120;keyOrder=0;textureRng=0x593a21u;arpRng=0x781a9u;spaceWrite={};for(auto& row:spaceDamp)for(auto& x:row)x=0;lfo=0;write=serial=0;rng=0x19a57u;initialized=false;slew=1-std::exp(-1/(rate*.01));delay.assign((size_t)rate+2,{});const double times[]={.0297,.0371,.0411,.0437};for(int i=0;i<4;++i)space[i].assign((size_t)(rate*times[i])+1,{});}
    int active()const{int n=0;for(const auto&v:voices)n+=v.active;return n;}
    // MIDI events are dispatched at their sample offsets by BuiltinInstrument.
    void noteOn(int channel,int note,double velocity){
        channel=std::clamp(channel,1,16);note=std::clamp(note,0,127);
        if(velocity<=0){noteOff(channel,note);return;}
        if(arpMode){auto&a=arps[channel-1];bool down=false;for(const auto&k:a.keys)down|=k.down;
            if(latch&&!down){releaseArp(channel-1);a={};}
            setKey(a,note,{++keyOrder,std::clamp(velocity,0.,1.),true});return;}
        voiceNoteOn(channel,note,velocity);
    }
private:
    void voiceNoteOn(int channel,int note,double velocity){
        channel=std::clamp(channel,1,16);note=std::clamp(note,0,127);const int ch=channel-1;
        if(velocity<=0){noteOff(channel,note);return;}
        bool overlap=false;for(const auto& h:held[ch])overlap|=h.order>0;
        held[ch][note]={++serial,std::clamp(velocity,0.0,1.0)};
        auto mono=std::find_if(voices.begin(),voices.end(),[&](const Voice&v){return v.active&&v.channel==channel&&v.down;});
        if(mode&&mono!=voices.end()){
            auto&v=*mono;target(v,note,glideMs>0&&(always||overlap));v.velocity=velocity;v.serial=serial;
            if(mode==1){v.stage=0;v.envelope=0;}v.down=true;lastPitch[ch]=note;hasLast[ch]=true;return;
        }
        auto it=std::find_if(voices.begin(),voices.end(),[](const Voice&v){return !v.active;});
        if(mode){auto released=std::find_if(voices.begin(),voices.end(),[&](const Voice&v){return v.active&&v.channel==channel;});if(released!=voices.end())it=released;}
        if(it==voices.end())it=std::min_element(voices.begin(),voices.end(),[](const Voice&a,const Voice&b){return a.serial<b.serial;});
        const auto old=*it;*it={};auto&v=*it;v.active=v.down=true;v.channel=channel;v.velocity=std::clamp(velocity,0.0,1.0);v.serial=serial;
        v.pitch=hasLast[ch]?lastPitch[ch]:note;target(v,note,hasLast[ch]&&glideMs>0&&(always||overlap));lastPitch[ch]=note;hasLast[ch]=true;
        for(int o=0;o<2;++o)for(int u=0;u<3;++u)v.phase[o][u]=u==0?0:(o*.17+u*.23);
        if(old.active){v.fade=64;for(int c=0;c<2;++c)v.tail[c]=old.last[c];}
    }
public:
    void noteOff(int channel,int note){
        channel=std::clamp(channel,1,16);note=std::clamp(note,0,127);
        if(arpMode){auto&a=arps[channel-1];a.keys[note].down=false;if(!latch&&!sustain[channel-1])setKey(a,note,{});return;}
        channel=std::clamp(channel,1,16);note=std::clamp(note,0,127);const int ch=channel-1;held[ch][note]={};
        int fallback=-1;uint64_t order=0;for(int i=0;i<128;++i)if(held[ch][i].order>order){order=held[ch][i].order;fallback=i;}
        for(auto&v:voices)if(v.active&&v.channel==channel&&v.note==note){
            if(mode&&fallback>=0){target(v,fallback,glideMs>0);v.velocity=held[ch][fallback].velocity;v.down=true;if(mode==1){v.stage=0;v.envelope=0;}}
            else {v.down=false;if(!sustain[ch])v.stage=3;}
        }
    }
    void pitchWheel(int ch,int value){bend[std::clamp(ch,1,16)-1]=(std::clamp(value,0,16383)-8192)/8192.0;}
    void controller(int ch,int number,int value){ch=std::clamp(ch,1,16);const int c=ch-1;
        if(number==1)wheel[c]=value/127.0;
        if(number==64){sustain[c]=value>=64;if(!sustain[c])for(auto&v:voices)if(v.channel==ch&&!v.down)v.stage=3;}
        if(number==64&&!sustain[c]&&!latch)for(int n=0;n<128;++n)if(!arps[c].keys[n].down)setKey(arps[c],n,{});
        if(arpMode&&(number==120||number==123)){releaseArp(c);arps[c]={};}
        if(number==123){held[c]={};for(auto&v:voices)if(v.channel==ch){v.down=false;if(!sustain[c])v.stage=3;}}
        if(number==120){held[c]={};hasLast[c]=false;for(auto&v:voices)if(v.channel==ch)v={};sustain[c]=false;for(auto&v:delay)v={};for(auto& line:space)for(auto& v:line)v={};for(auto& row:spaceDamp)for(auto& x:row)x=0;}
    }
    template<class Params> std::array<float,2> tick(const Params& p){
        if(!initialized){for(int i=0;i<64;++i)smooth[i]=p[i];initialized=true;}
        for(int i=2;i<24;++i)smooth[i]+=(p[i]-smooth[i])*slew;
        for(int i:{29,32,33,34})smooth[i]+=(p[i]-smooth[i])*slew;
        for(int i=36;i<48;++i)smooth[i]+=(p[i]-smooth[i])*slew;
        for(int i:{54,55,57,59,60,61,62,63})smooth[i]+=(p[i]-smooth[i])*slew;
        arpTick();
        const auto&a=smooth;const int unison=p[24]>=.5?3:1;
        textureMotion+=a[37]/rate;textureMotion-=std::floor(textureMotion);
        waveMotion+=a[61]/rate;waveMotion-=std::floor(waveMotion);
        const double scan=std::sin(tau*waveMotion)*a[60]*.01;
        const int banks[2]={std::clamp((int)std::round(p[56]),0,SynthWaveforms::count),std::clamp((int)std::round(p[58]),0,SynthWaveforms::count)};
        const double positions[2]={std::clamp(a[57]*.01+scan,0.,1.),std::clamp(a[59]*.01+scan,0.,1.)};

        const int shape=std::clamp((int)p[30],0,3);const double mod=shape==1?1-4*std::abs(lfo-.5):shape==2?2*lfo-1:shape==3?(lfo<.5?1:-1):std::sin(tau*lfo);lfo+=a[16]/rate;lfo-=std::floor(lfo);
        const double attack=1/(rate*std::max(1.0,a[12])*.001),decay=std::exp(-6.907755/(rate*std::max(5.0,a[13])*.001));
        const double release=std::exp(-6.907755/(rate*std::max(5.0,a[15])*.001));
        double out[2]{};
        for(auto&v:voices){if(!v.active)continue;
            if(v.stage==0){v.envelope+=attack;if(v.envelope>=1){v.envelope=1;v.stage=1;}}
            else if(v.stage==1){v.envelope=a[14]*.01+(v.envelope-a[14]*.01)*decay;if(std::abs(v.envelope-a[14]*.01)<.0001)v.stage=2;}
            else if(v.stage==2)v.envelope=a[14]*.01;
            else {v.envelope*=release;if(v.envelope<.00001){v={};continue;}}
            if(v.glideLeft>0){v.pitch+=v.step;if(--v.glideLeft==0)v.pitch=v.target;}
            const int channel=v.channel-1;
            const double base=440*std::pow(2.0,(v.pitch-69+bend[channel]*bendRange+mod*(a[18]+wheel[channel]*40)/100)/12);
            double osc[2]{};
            for(int o=0;o<2;++o)for(int u=0;u<unison;++u){
                const double spread=unison==1?0:u-1.0;
                const double hz=base*std::pow(2.0,((o?a[3]:0)+(o?a[33]:a[32])/100+spread*a[4]/100)/12);
                const double dt=std::min(.45,hz/rate);double& phase=v.phase[o][u];
                double shapedPhase=phase;if(o==0&&a[40]>0){shapedPhase+=std::sin(tau*v.fmPhase[u])*a[40]*.004;shapedPhase-=std::floor(shapedPhase);v.fmPhase[u]+=std::min(.45,dt*a[41]);v.fmPhase[u]-=std::floor(v.fmPhase[u]);}
                if(a[62+o]!=0)shapedPhase=SynthWaveforms::warp(shapedPhase,a[62+o]*.01);
                const double value=banks[o]?SynthWaveforms::library().sample(banks[o]-1,shapedPhase,positions[o],dt):wave(std::clamp((int)std::round(p[o]),0,3),shapedPhase,dt,a[29]*.01);
                const double sample=value*(o?a[2]*.01:1-a[2]*.01)/unison;
                phase+=dt;phase-=std::floor(phase);const double pan=spread*a[5]*.007;
                osc[0]+=sample*(1-pan);osc[1]+=sample*(1+pan);
            }
            const double sub=std::sin(tau*v.sub)*a[6]*.01,n=noise()*a[7]*.01;
            v.sub+=std::min(.45,base*.5/rate);v.sub-=std::floor(v.sub);
            if(a[42]>0){v.ringPhase+=std::min(.45,base*a[41]/rate);v.ringPhase-=std::floor(v.ringPhase);}
            double texture[2]{};
            if(p[35]>=.5&&a[36]>0){const int type=std::clamp((int)std::round(p[35]),1,5);const double motion=std::sin(tau*textureMotion);
                v.texturePhase+=base/rate;v.texturePhase=std::fmod(v.texturePhase,4096.);
                const double colour=1-std::exp(-tau*std::min(rate*.4,a[38])/rate);
                for(int c=0;c<2;++c){const double phase=v.texturePhase+c*a[39]*.003;
                    double source=random(textureRng);
                    if(type==2){if(std::abs(source)>.995)v.dust[c]=source;v.dust[c]*=.997;source=v.dust[c]*3;}
                    else if(type==3)source=(std::sin(tau*phase*1.41421356)+std::sin(tau*phase*2.71828+motion*2))*.5;
                    else if(type==4)source=(std::sin(tau*phase*2.01)+std::sin(tau*phase*3.99)+std::sin(tau*phase*7.03))*.33;
                    else if(type==5)source=source*.35+std::sin(tau*phase*.501+motion)*.65;
                    v.textureColour[c]+=colour*(source-v.textureColour[c]);texture[c]=v.textureColour[c]*a[36]*.01*(.8+.2*std::sin(tau*textureMotion+c*a[39]*.01));
                }const double mid=(texture[0]+texture[1])*.5;for(auto& t:texture)t=mid+(t-mid)*a[39]*.01;
            }
            const double cutoff=std::clamp(a[8]*std::pow(2.0,a[10]*v.envelope+mod*a[17]+(v.pitch-60)/12*a[34]*.01),20.0,rate*.4);
            // Topology-preserving state-variable lowpass; bounded resonance.
            const double g=std::tan(tau*.5*cutoff/rate),k=2-1.85*a[9]*.01,den=1/(1+g*(g+k));
            const double strength=(1-a[19]*.01)+a[19]*.01*v.velocity,drive=std::pow(10.0,a[11]/20);
            for(int c=0;c<2;++c){double input=(osc[c]+sub+n+texture[c])*.3;
                if(a[42]>0)input*=1-a[42]*.01+a[42]*.01*std::sin(tau*v.ringPhase);
                if(a[43]>0)input=std::sin(input*(1+a[43]*.12))/(1+a[43]*.015);
                const double b=(v.s1[c]+g*(input-v.s2[c]))*den,low=v.s2[c]+g*b;
                v.s1[c]=2*b-v.s1[c];v.s2[c]=2*low-v.s2[c];
                const double filtered=p[31]<.5?low:p[31]<1.5?input-k*b-low:b;
                double y=std::tanh(filtered*drive)*v.envelope*strength;
                if(a[54]>0)y*=1-a[54]*.005*(1-mod);
                if(a[55]>0)y*=1+(c?1:-1)*mod*a[55]*.007;
                if(v.fade)y+=v.tail[c]*v.fade/64.0;
                v.last[c]=y;out[c]+=y;
            }if(v.fade)--v.fade;
        }
        if(a[45]>0){const double levels=std::pow(2.,std::round(a[44])-1);for(auto&x:out)x+=(std::round(x*levels)/levels-x)*a[45]*.01;}
        if(a[46]>0){double wet[2]{};for(int j=0;j<4;++j){auto& cell=space[j][spaceWrite[j]];const double feedback=std::pow(.001,space[j].size()/rate/std::max(.2,a[47]));for(int c=0;c<2;++c){spaceDamp[j][c]+=.25*(cell[c]-spaceDamp[j][c]);wet[c]+=cell[c]*.25;cell[c]=out[c]+spaceDamp[j][1-c]*feedback;}spaceWrite[j]=(spaceWrite[j]+1)%space[j].size();}for(int c=0;c<2;++c)out[c]+=wet[c]*a[46]*.01;}
        const double offset=std::clamp(a[21]*rate*.001,1.0,(double)delay.size()-2);
        double read=(double)write-offset;if(read<0)read+=delay.size();const auto i=(size_t)read;const double f=read-i;
        double echo[2];for(int c=0;c<2;++c)echo[c]=delay[i][c]*(1-f)+delay[(i+1)%delay.size()][c]*f;
        for(int c=0;c<2;++c){delay[write][c]=out[c]+echo[1-c]*a[22]*.01;out[c]=(out[c]+echo[c]*a[20]*.01)*std::pow(10.0,a[23]/20);}
        write=(write+1)%delay.size();
        return {(float)std::tanh(out[0]),(float)std::tanh(out[1])};
    }
};
}
