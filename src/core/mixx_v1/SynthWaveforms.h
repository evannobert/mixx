#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <complex>

namespace mixxdsp {
// Original procedural tables. Shared, immutable storage is built before audio starts.
class SynthWaveforms {
public:
    static constexpr int count=32,frames=5,levels=8,length=1024;
    struct Name {const char* category;const char* name;};
    inline static constexpr std::array<Name,count> names{{
        {"Analog","Basic Morph"},{"Analog","Silky Saw"},{"Analog","Pulse Sweep"},{"Analog","Rounded Square"},
        {"Analog","Vintage Organ"},{"Analog","Reed Stack"},{"Analog","Sync Sweep"},{"Analog","Dual Peaks"},
        {"Digital","Razor Teeth"},{"Digital","Bent Glass"},{"Digital","Phase Maze"},{"Digital","Pixel Steps"},
        {"Digital","Wire Comb"},{"Digital","Split Peaks"},{"Digital","Laser Spiral"},{"Digital","Chaos Harmonics"},
        {"Spectral","Copper Bloom"},{"Spectral","Odd Prism"},{"Spectral","Harmonic Ladder"},{"Spectral","Metallic Teeth"},
        {"Spectral","Octave Cloud"},{"Spectral","Spectral Tilt"},{"Spectral","Bell Stack"},{"Spectral","Glass Cluster"},
        {"Vowel","A-E-I-O-U"},{"Vowel","Talking Reed"},{"Vowel","Hollow Choir"},{"Vowel","Robot Mouth"},
        {"Vowel","Vowel Bass"},{"Vowel","Whisper Formants"},{"Vowel","Nasal Sweep"},{"Vowel","Throat Growl"}
    }};
    static const SynthWaveforms& library(){static const SynthWaveforms tables;return tables;}
    static double warp(double phase,double amount){
        phase-=std::floor(phase);if(amount==0)return phase;
        const double split=.5+std::clamp(amount,-1.,1.)*.43;
        return phase<split?.5*phase/split:.5+.5*(phase-split)/(1-split);
    }
    double sample(int bank,double phase,double position,double dt)const{
        bank=std::clamp(bank,0,count-1);phase-=std::floor(phase);
        const double frame=std::clamp(position,0.,1.)*(frames-1);const int f=(int)frame,ff=std::min(f+1,frames-1);
        // Crossfade only between spectra whose harmonics are below Nyquist.
        const double mip=std::clamp(std::log2(std::max(1e-12,dt)*256/.45),0.,(double)(levels-1));
        const int l=(int)mip,ll=std::min(l+1,levels-1);const double x=phase*length;const int i=(int)x,j=(i+1)%length;
        auto read=[&](int fr,int level){const auto&t=tables[(size_t)bank][(size_t)fr][(size_t)level];return t[(size_t)i]+(t[(size_t)j]-t[(size_t)i])*(x-i);};
        auto blend=[&](int fr){return read(fr,l)+(read(fr,ll)-read(fr,l))*(mip-l);};
        const double a=blend(f);return a+(blend(ff)-a)*(frame-f);
    }
private:
    static constexpr double pi=3.14159265358979323846,tau=2*pi;
    using Spectrum=std::array<std::complex<double>,length>;
    using Table=std::array<float,length>;
    std::array<std::array<std::array<Table,levels>,frames>,count> tables{};
    static std::complex<double> sine(double amplitude,double phase=0){return {.5*amplitude*std::sin(phase),-.5*amplitude*std::cos(phase)};}
    static std::complex<double> pulse(int h,double duty){return {std::sin(tau*h*duty)/(pi*h),(std::cos(tau*h*duty)-1)/(pi*h)};}
    static std::complex<double> coefficient(int bank,int h,double p){
        const int family=bank/8,id=bank%8;double amp=0,phase=0;
        if(family==0){
            switch(id){
                case 0:{const int frame=(int)std::round(p*4);if(frame==0)return h==1?sine(1):std::complex<double>{};if(frame==1)return h%2?sine(8/(pi*pi*h*h),h%4==1?0:pi):std::complex<double>{};if(frame==2)return sine(-2/(pi*h));return pulse(h,frame==3?.5:.12);}
                case 1:amp=-2/(pi*std::pow((double)h,1.05+p*.7));break;
                case 2:return pulse(h,.08+p*.84);
                case 3:amp=h%2?4/(pi*std::pow((double)h,1.1+p*1.8)):0;break;
                case 4:amp=(h==1?1.:h==2?.8-p*.6:h==3?.15+p*.6:h==4?.5*p:h==8?.3*p:0);break;
                case 5:amp=(h%2?1.:.3+p*.6)/std::pow((double)h,1.4-p*.6);phase=h*p*.5;break;
                case 6:amp=std::sin(pi*h/(1.5+p*5))/(h*.55);phase=h*.3;break;
                case 7:amp=(1+std::cos(tau*h*(.12+p*.3)))/std::pow((double)h,1.2);break;
            }
        }else if(family==1){
            switch(id){
                case 0:amp=(h%3==0?.2:1.)/std::pow((double)h,.65+p*.8);phase=h*p*.22;break;
                case 1:amp=std::sin(h*(.45+p*1.8))/std::pow((double)h,1.1);phase=h*h*.04;break;
                case 2:amp=1/std::pow((double)h,1.15);phase=std::sin(h*.65+p*tau)*3;break;
                case 3:amp=(h%(3+(int)(p*9))==0?.1:1.)/std::pow((double)h,.8+p*.9);phase=h%2?0:pi;break;
                case 4:amp=(.12+.88*std::pow(std::cos(h*(.22+p*.6)),8))/std::pow((double)h,.75);break;
                case 5:amp=std::cos(h*(.2+p*1.2))/std::pow((double)h,1.05);phase=h*.8;break;
                case 6:amp=std::exp(-std::pow((h-(2+p*22))/4,2))+.2/h;phase=h*h*.15;break;
                case 7:amp=(.2+.8*std::abs(std::sin(h*12.9898+(p+1)*78.233)))/std::pow((double)h,1.1);phase=std::sin(h*3.71+p*8)*pi;break;
            }
        }else if(family==2){
            switch(id){
                case 0:amp=.3/h+std::exp(-std::pow((h-(3+p*18))/3,2));break;
                case 1:amp=h%2?1/std::pow((double)h,1.8-p*1.1):.03/h;phase=h*.12;break;
                case 2:amp=.12/h+std::exp(-std::pow((h-(1+p*30))/1.5,2));break;
                case 3:amp=(h%4==(int)(p*3)?.8:.07)/std::sqrt((double)h);phase=h*.9;break;
                case 4:amp=(h==1||h==2||h==4||h==8||h==16||h==32)?std::pow((double)h,-.7+p*.5):0;break;
                case 5:amp=1/std::pow((double)h,2.4-p*1.9);phase=h%2?0:pi*.5;break;
                case 6:amp=(h==1?1:h==3?.5:h==7?.7*p:h==11?.6*p:h==19?.35:0);phase=h*p;break;
                case 7:amp=.18/h+std::exp(-std::pow((h-(5+p*13))/1.3,2))+.5*std::exp(-std::pow((h-(14+p*18))/2,2));phase=h*.62;break;
            }
        }else{
            constexpr double vowels[5][3]={{5,12,20},{3,17,25},{2,20,30},{4,9,18},{2,6,17}};
            const double at=p*4;const int a=(int)at,b=std::min(a+1,4);
            for(int k=0;k<3;++k){double centre=vowels[a][k]+(vowels[b][k]-vowels[a][k])*(at-a);centre*=.8+id*.085;
                const double width=.9+id*.2+k*.65;amp+=(1-k*.2)*std::exp(-std::pow((h-centre)/width,2));}
            amp+=.22/h;if(id==2&&h%2==0)amp*=.2;if(id==3)phase=h*.8;if(id==4)amp/=std::sqrt((double)h);if(id==5)phase=std::sin(h*7.31)*pi;if(id==6)amp*=h%2?1:.25;if(id==7){phase=h*.35;amp*=.5+.5*std::cos(h*.7);}
        }
        if(h==1)amp+=.35;return sine(amp,phase);
    }
    static void inverse(Spectrum& data){
        for(int i=1,j=0;i<length;++i){int bit=length>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(data[(size_t)i],data[(size_t)j]);}
        for(int size=2;size<=length;size*=2){const auto step=std::polar(1.,tau/size);for(int start=0;start<length;start+=size){std::complex<double> w{1,0};for(int j=0;j<size/2;++j){auto a=data[(size_t)(start+j)],b=data[(size_t)(start+j+size/2)]*w;data[(size_t)(start+j)]=a+b;data[(size_t)(start+j+size/2)]=a-b;w*=step;}}}
    }
    SynthWaveforms(){
        for(int bank=0;bank<count;++bank)for(int frame=0;frame<frames;++frame){
            Spectrum spectrum{};for(int h=1;h<=128;++h){spectrum[(size_t)h]=coefficient(bank,h,frame/(double)(frames-1));spectrum[(size_t)(length-h)]=std::conj(spectrum[(size_t)h]);}
            for(int level=0;level<levels;++level){auto data=spectrum;const int limit=128>>level;for(int h=limit+1;h<=128;++h)data[(size_t)h]=data[(size_t)(length-h)]={};inverse(data);
                double peak=0;for(const auto&v:data)peak=std::max(peak,std::abs(v.real()));
                const double gain=.9/std::max(peak,.001);for(int i=0;i<length;++i)tables[(size_t)bank][(size_t)frame][(size_t)level][(size_t)i]=(float)(data[(size_t)i].real()*gain);
            }
        }
    }
};
}
