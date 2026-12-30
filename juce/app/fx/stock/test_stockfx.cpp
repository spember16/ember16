// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [fxstock] Mac test harness (not part of the app build): clang++ -std=c++17 -O2 -I juce/app juce/app/fx/stock/test_stockfx.cpp -o /tmp/fxt && /tmp/fxt
#include "fx/stock/StockFx.h"
#include <cstdio>
#include <chrono>
#include <vector>
#include <memory>
using namespace fx; using namespace fx::stock;
static const double SR=44100;
std::unique_ptr<Unit> mk(const TypeInfo& t){ auto u=std::unique_ptr<Unit>(t.create()); u->prepare(SR,64); u->setTempo(120); return u; }
// run whole buffer in 64-frame blocks
void run(Unit& u, std::vector<float>& L, std::vector<float>& R){ for(size_t i=0;i<L.size();i+=64){int n=std::min<size_t>(64,L.size()-i); u.process(&L[i],&R[i],n);} }
double rms(const std::vector<float>& x,size_t a,size_t b){double s=0;for(size_t i=a;i<b;i++)s+=x[i]*x[i];return std::sqrt(s/(b-a));}
double gainAt(const TypeInfo& t, std::vector<std::pair<int,int>> ps, double f, double amp=0.25){
  auto u=mk(t); for(auto&p:ps)u->setParam(p.first,p.second);
  size_t N=SR*0.5; std::vector<float>L(N),R(N); for(size_t i=0;i<N;i++){L[i]=R[i]=amp*std::sin(2*M_PI*f*i/SR);} run(*u,L,R);
  return 20*std::log10(rms(L,N/2,N)/(amp/std::sqrt(2)));}
int main(){
  bool bad=false;
  // round-trip of demo-project values: norm -> int -> norm
  struct RT{const TypeInfo*t;int k;double n;} rt[]={{&kChorusType,4,35.0/99},{&kChorusType,0,0.5555555},{&kChorusType,1,0.54},{&kChorusType,2,0.25},{&kFlangerType,3,5.0/69},{&kFlangerType,4,0.3535353},{&kFlangerType,2,0.0388889},{&kInsertDelayType,0,0.49494949},{&kLoFiType,3,0.566},{&kLoFiType,4,5.0/98},{&kChorusType,5,0.67}};
  for(auto&r:rt){auto&p=r.t->params[r.k];int v=p.minValue+(int)std::lround(r.n*(p.maxValue-p.minValue));double back=(double)(v-p.minValue)/(p.maxValue-p.minValue);printf("RT %-10s %-10s n=%.6f -> %d -> %.6f %s\n",r.t->displayName,p.name,r.n,v,back,std::fabs(back-r.n)<2e-6?"ok":"MISMATCH");}
  // EQ responses
  printf("EQ peak B1 1kHz(v=566) +12dB Q1: ");
  for(double f:{250.,500.,1000.,2000.,4000.}) printf("%.0f:%+.1f ",f,gainAt(kEq2BandType,{{0,566},{1,12},{2,10},{4,0},{6,2}},f)); printf("\n");
  printf("EQ B1 lowshelf 200Hz -12, B2 hishelf 4k +6: ");
  for(double f:{50.,200.,1000.,4000.,12000.}) printf("%.0f:%+.1f ",f,gainAt(kEq2BandType,{{0,333},{1,-12},{2,7},{3,767},{4,6},{5,7},{6,0},{7,1}},f)); printf("\n");
  printf("MMF LPF 24dB cut(v=566 ~1k) Q0.7: ");
  for(double f:{250.,1000.,2000.,4000.,8000.}) printf("%.0f:%+.1f ",f,gainAt(kMultiModeFilterType,{{0,566},{2,7},{6,0},{7,2}},f)); printf("\n");
  printf("MMF HPF 12dB: ");
  for(double f:{125.,250.,500.,1000.,4000.}) printf("%.0f:%+.1f ",f,gainAt(kMultiModeFilterType,{{0,566},{2,7},{6,1},{7,1}},f)); printf("\n");
  printf("MMF BPF Q5: ");
  for(double f:{250.,500.,1000.,2000.,4000.}) printf("%.0f:%+.1f ",f,gainAt(kMultiModeFilterType,{{0,566},{2,50},{6,2},{7,1}},f)); printf("\n");
  printf("MMF type OFF gain +6: 1k:%+.1f\n",gainAt(kMultiModeFilterType,{{1,6},{6,6}},1000));
  // Delay time measurement: impulse
  { auto u=mk(kInsertDelayType); u->setParam(0,250); u->setParam(1,0); u->setParam(5,100); size_t N=SR; std::vector<float>L(N),R(N); L[100]=R[100]=1; run(*u,L,R);
    size_t pk=0; for(size_t i=0;i<N;i++) if(std::fabs(L[i])>std::fabs(L[pk]))pk=i; printf("DELAY 250ms free: echo at %.2f ms amp %.3f\n",(pk-100)*1000/SR,L[pk]);
    u=mk(kInsertDelayType); u->setParam(6,1); u->setParam(0,10+ (int)std::lround(3.0/5*990)); u->setParam(5,100); std::fill(L.begin(),L.end(),0);std::fill(R.begin(),R.end(),0); L[100]=1; run(*u,L,R);
    pk=0; for(size_t i=0;i<N;i++) if(std::fabs(L[i])>std::fabs(L[pk]))pk=i; printf("DELAY sync idx3 (1 beat @120 = 500ms): echo at %.2f ms\n",(pk-100)*1000/SR);
    u=mk(kInsertDelayType); u->setParam(0,100); u->setParam(1,50); u->setParam(5,75); std::fill(L.begin(),L.end(),0);std::fill(R.begin(),R.end(),0); L[100]=1; run(*u,L,R);
    printf("DELAY 100ms fb50 mix75: dry %.3f e1 %.3f e2 %.3f e3 %.3f\n",L[100],L[100+4410],L[100+8820],L[100+13230]); }
  // Compressor static curve
  { printf("COMP thr -20 ratio 4 (peak, hard): in->out dB: ");
    for(double in:{-40.,-20.,-10.,0.}){ double a=std::pow(10,in/20)*std::sqrt(2.0); auto g=gainAt(kCompressorType,{{0,-20},{1,40},{2,21},{3,50}},1000,a); printf("%.0f->%.1f ",in,in+g);} printf("\n");
    printf("COMP soft knee thr -20 r4: "); for(double in:{-40.,-30.,-20.,-10.,0.}){ double a=std::pow(10,in/20)*std::sqrt(2.0); auto g=gainAt(kCompressorType,{{0,-20},{1,40},{2,21},{3,50},{6,1}},1000,a); printf("%.0f->%.1f ",in,in+g);} printf("\n"); }
  // Ducker envelope
  { auto u=mk(kDuckerType); u->setParam(0,1000); u->setParam(2,2000); u->setParam(5,100); size_t N=SR*0.5; std::vector<float>L(N,1.f),R(N,1.f);
    u->setParam(8,1); run(*u,L,R); printf("DUCKER atk100ms rel200ms depth100 linear: g(0)=%.2f g(50ms)=%.2f g(100ms)=%.2f g(200ms)=%.2f g(300ms)=%.2f g(400ms)=%.2f\n",L[0],L[2205],L[4410],L[8820],L[13230],L[17640]);
    u=mk(kDuckerType); u->setParam(0,1000); u->setParam(1,127); u->setParam(2,2000); u->setParam(5,50); std::fill(L.begin(),L.end(),1.f);std::fill(R.begin(),R.end(),1.f); u->setParam(8,1); run(*u,L,R);
    printf("DUCKER curve 127 depth50: g(25ms)=%.2f g(50ms)=%.2f g(100ms)=%.2f\n",L[1102],L[2205],L[4410]); }
  // Chorus/flanger/phaser modulation sanity: output rms of 1k sine vs input, and LFO rate via envelope
  printf("CHORUS default 1k: %+.2f dB  FLANGER: %+.2f dB  PHASER: %+.2f dB\n",gainAt(kChorusType,{},1000),gainAt(kFlangerType,{},1000),gainAt(kPhaserType,{},1000));
  // LFO rate: period of the output envelope (5 ms frames) by autocorrelation; sine 1 kHz (chorus/flanger) / 2 kHz (phaser)
  auto lfoPeriod=[&](const TypeInfo& t, std::vector<std::pair<int,int>> ps, double f){ auto u=mk(t); for(auto&p:ps)u->setParam(p.first,p.second);
    size_t N=SR*8; std::vector<float>L(N),R(N); for(size_t i=0;i<N;i++)L[i]=R[i]=0.25*std::sin(2*M_PI*f*i/SR); run(*u,L,R);
    size_t per=(size_t)std::lround(SR/f); size_t fr=per*std::max<size_t>(1,(size_t)std::lround(0.02*f)); double fs=(double)fr/SR; std::vector<double>e; for(size_t i=SR/2;i+fr<N;i+=fr) e.push_back(rms(L,i,i+fr)); double m=0; for(double v:e)m+=v; m/=e.size(); for(double&v:e)v-=m;
    // mean-removed envelope: upward zero crossings -> period
    std::vector<size_t> up; for(size_t i=1;i<e.size();i++) if(e[i-1]<0&&e[i]>=0) up.push_back(i);
    if(up.size()<2) return 0.0; return (double)(up.back()-up.front())/(up.size()-1)*fs; };
  printf("LFO CHORUS rate 1.0Hz (v10, width100 delay10ms mix100): period %.3f s\n", lfoPeriod(kChorusType,{{0,10},{1,100},{3,100},{5,100}},40));
  printf("LFO CHORUS sync idx(v=1+0.33*99) @120: period %.3f s\n", lfoPeriod(kChorusType,{{6,1},{0,34},{1,100},{3,100},{5,100}},40));
  printf("LFO FLANGER rate 0.50Hz (v50): period %.3f s\n", lfoPeriod(kFlangerType,{{0,50},{4,0},{3,70}},40));
  printf("LFO PHASER rate 0.50Hz: envelope period %.3f s (NOT the LFO period: several notches pass a test tone per sweep; inconclusive)\n", lfoPeriod(kPhaserType,{{0,50},{3,0},{1,40},{4,0}},300));
  { auto u=mk(kFlangerType); u->setParam(4,99); u->setParam(3,1); size_t N=SR*5; std::vector<float>L(N),R(N); unsigned s=7; for(size_t i=0;i<N;i++){s=s*1664525+1013904223; L[i]=R[i]=((int)(s>>9)-(1<<22))*1e-7f;} run(*u,L,R);
    float pk=0; for(auto v:L)pk=std::max(pk,std::fabs(v)); printf("FLANGER FB 99 delay 0.1ms noise in(pk .42): out peak %.2f %s\n",pk,std::isfinite(pk)&&pk<20?"stable":"UNSTABLE"); }
  // LoFi
  printf("LOFI default 1k: %+.2f dB; bits 4 (v3) 1k: %+.2f dB\n",gainAt(kLoFiType,{},1000),gainAt(kLoFiType,{{2,3}},1000));
  printf("DIST default 1k amp .25: %+.2f dB\n",gainAt(kDistortionType,{},1000));
  // CPU per effect: 64-frame blocks, noise input
  const TypeInfo* all[15]; for(int i=0;i<10;i++)all[i]=types()[i]; for(int i=0;i<5;i++)all[10+i]=extraTypes()[i];
  for(auto*t:all){ auto u=mk(*t); if(t==&kDuckerType){} std::vector<float>L(64),R(64); unsigned s=1; int blocks=200000;
    auto t0=std::chrono::high_resolution_clock::now();
    for(int b=0;b<blocks;b++){ for(int i=0;i<64;i++){s=s*1664525+1013904223; L[i]=((int)(s>>9)-(1<<22))*1e-7f; R[i]=L[i];} if(t==&kDuckerType && b%100==0) u->setParam(8,1); if(b%50==0) u->setParam(0,t->params[0].minValue+(b/50)%((t->params[0].maxValue-t->params[0].minValue)+1)); u->process(L.data(),R.data(),64);} 
    auto t1=std::chrono::high_resolution_clock::now(); double us=std::chrono::duration<double,std::micro>(t1-t0).count()/blocks;
    bool fin=std::isfinite(L[0])&&std::isfinite(R[63]); if(!fin)bad=true;
    printf("CPU %-11s %.3f us/block (64fr)  %s\n",t->displayName,us,fin?"":"NONFINITE"); }
  // denormal: silence after signal
  for(int i=0;i<10;i++){ auto u=mk(*types()[i]); std::vector<float>L(64,0.f),R(64,0.f); L[0]=1; u->process(L.data(),R.data(),64); for(int b=0;b<20000;b++){std::fill(L.begin(),L.end(),0.f);std::fill(R.begin(),R.end(),0.f);u->process(L.data(),R.data(),64);} 
    auto t0=std::chrono::high_resolution_clock::now(); for(int b=0;b<20000;b++){std::fill(L.begin(),L.end(),0.f);std::fill(R.begin(),R.end(),0.f);u->process(L.data(),R.data(),64);} auto t1=std::chrono::high_resolution_clock::now();
    printf("SILENT-TAIL %-11s %.3f us/block\n",types()[i]->displayName,std::chrono::duration<double,std::micro>(t1-t0).count()/20000); }
  return bad;
}
