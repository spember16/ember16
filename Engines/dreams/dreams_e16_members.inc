/* SPDX-License-Identifier: GPL-3.0-only
 * DREAMS engine (EMBER16): the members the engine adds to Mutable Dreams' core (included at the end of `struct MdCore`
 * in gen/md_core_class.h, so it sees Dreams' own state and functions). docs/ENGINES.md section 8.
 *
 *   - the generator: Dreams' own sequencer, clocked by EMBER16's transport (as the CLAP's Host clock: 24 pulses a beat,
 *     START on a bar line), advanced in block_begin without rendering Dreams' own six voices; the notes it plays come
 *     out through emit_note, channel = part (track) 0..5, and play EMBER16 voices;
 *   - the host voice (HV): one EMBER16 voice slot = one Dreams voice, made for its part and model (hv_reset), played
 *     like Dreams' fire(), rendered by hv_body (Dreams' voice loop body, gen/md_voice_hv.inc);
 *   - the effects (fx_tail: grains, echo, room, shimmer, finish) on the summed voices and sends: shared_render.
 */

/* ---- one EMBER16 voice ---------------------------------------------------------------------------------------- */
enum { E16_TILE = Q, E16_PIECE = 128 };
struct HV {
 Voice v;                               /* Dreams' voice: the engine union, filters, envelope, smoothing, phases */
 elements::Exciter strike;              /* element_strike[i] */
 CedarState cedar;                      /* cedar_state[i] */
 KitVoice kit;                          /* a kit pad (part 4 of a kit Biome) */
 float kit_amp, kit_pan;
 uint32_t rnd;                          /* stmlib::Random's word while this voice renders */
 unsigned rng, vint_rng;                /* noise(), the vintage drift's draws */
 uint16_t vint_wait; float vint_target, vint_off;
 uint32_t quiet, nonfinite; float peak;
 float gsize_mod, gpos_mod;             /* this voice's LFO -> grain size / position (summed by shared_render) */
 int part, live, held_gate, released, is_kit;
 uint64_t stamp;                        /* the piece it rendered last (shared_render takes only this piece's) */
 alignas(16) float lr[2 * E16_PIECE], send[E16_PIECE], dsend[E16_PIECE], rsend[E16_PIECE];
};
void hv_destroy(HV &h){
 if(!h.live)return;
 VoiceEngine &e=h.v.engine;
 switch(h.v.model){
 case MD_FM:e.fm.~FMEngine();break;case MD_VA:e.va.~VirtualAnalogEngine();break;
 case MD_HARMONIC:e.additive.~AdditiveEngine();break;
 case MD_KICK:e.kick.~AnalogBassDrum();break;case MD_SNARE:e.snare.~AnalogSnareDrum();break;
 case MD_HAT:e.hat.~VoiceHat();break;case MD_RINGS:e.rings.~Resonator();break;
 case MD_ELEMENTS:e.elements.~Resonator();break;
 }
 h.live=0;
}
#define MD_HOT_RAM __attribute__((noinline,flatten))
#include "md_voice_hv.inc"
#undef MD_HOT_RAM
unsigned hv_noise_word(unsigned &r){return random_word(r);}
float hv_noise(HV &h){return (random_word(h.rng)>>8)*(1.0f/8388608.0f)-1.0f;}

/* ---- the engine's controls (set_param, audio thread; read by the voices) --------------------------------------- */
int e16_model=0;                        /* MODEL: 0 = the Biome's own per part, else 1 + a Dreams model for every part */
float e16_sound[6]={0,0,0,0,0,0};       /* SOUND page: offsets (-1..1) on tone, harmonics, shape, decay, cutoff, attack */
int e16_element_modes=16;               /* Elements' mode count for this piece (quantum's shared mode budget) */
uint64_t e16_piece=0;                   /* pieces rendered */
float e16_duck[E16_PIECE];bool e16_duck_identity=true;
std::atomic<uint32_t> e16_sounded{0};   /* the last piece a voice was rendered in (any core): no voice, no look at them */
unsigned e16_counter=0;                 /* voices started (their noise seeds) */
uint32_t e16_part_events[6]={0,0,0,0,0,0};   /* notes started per part (the screen's creatures) */
float e16_part_phase[6][4];             /* per part: tide, tide 2, breath, drift phases (run while the part sounds) */
uint8_t e16_part_active[6];
void e16_voice_track(const HV &h,md_track &t){
 t.model=h.v.model;
 int32_t *f[6]={&t.tone,&t.harm,&t.shape,&t.decay,&t.cutoff,&t.attack};
 for(int k=0;k<6;k++)if(e16_sound[k]!=0.f)*f[k]=bound(*f[k]+(int)lrintf(e16_sound[k]*1000.f),0,1000);
}
int e16_part_model(int part){return e16_model>0?e16_model-1:patch.track[part].model;}

/* fire() on the duck source: the duck envelope starts again from this piece's first frame (Dreams: from the quantum
 * that follows the note) */
unsigned e16_n=0;int e16_emitting=0;
void e16_duck_restart(){
 const float duckdec=1.0f-1.0f/(MD_RATE*(.04f+unit(patch.duck_release)*1.46f));
 for(unsigned k=0;k<e16_n&&k<E16_PIECE;k++){e16_duck[k]=1-duckenv*unit(patch.duck_amount)*.9f;duckenv*=duckdec;if(e16_duck[k]!=1.f)e16_duck_identity=false;}
}
/* audio thread: a note starts on this voice (Dreams' fire(), for a voice of its own) */
void hv_start(HV &h,int part,float pitch,float velocity){
 part=part<0?0:part%6;
 h.part=part;h.released=0;h.peak=0;h.quiet=0;h.nonfinite=0;
 h.rnd=stmlib::Random::state();
 h.rng=rng^(e16_counter*0x9e3779b9u);h.vint_rng=vint_rng^(e16_counter*0x85ebca6bu);e16_counter++;
 h.vint_wait=0;h.vint_target=h.vint_off=0;
 e16_part_events[part]++;
 link_hit((unsigned)part,velocity);
 if(part==patch.duck_source&&!patch.track[part].mute){duckenv=1;if(e16_emitting)e16_duck_restart();}   /* (a host note before the
                                                                   piece: block_begin computes this piece's duck from it) */
 if(patch.kit.enabled&&part>3){hv_destroy(h);h.is_kit=0;h.v.active=0;return;}   /* (a kit replaces parts 4-6: Dreams' clap_play) */
 if(patch.kit.enabled&&part==3){                       /* a kit pad (kit_fire, one sample voice) */
  hv_destroy(h);h.is_kit=1;h.v.active=1;
  const unsigned pad=kit_note((int)lrintf(pitch));const md_pad &p=patch.kit.pads[pad];KitVoice &v=h.kit;
  memset(&v,0,sizeof v);v.pad=pad;v.sample=patch.kit.bank*8+pad;v.end=kit_samples[v.sample].size-1;v.next=kit_samples[v.sample].data;v.block=0xffffffffu;
  v.rate=(16000.f/MD_RATE)*stmlib::SemitonesToRatio((float)p.tune);v.gain=velocity*unit(p.level)*.25f;v.env=1;v.age=1;
  v.cut=.02f+.55f*unit(p.cutoff)*unit(p.cutoff);v.decay=1.f-1.f/(MD_RATE*(.008f+.9f*unit(p.decay)*unit(p.decay)));
  h.kit_amp=patch.track[3].mute?0:unit(patch.track[3].level)*expression[3];h.kit_pan=unit(patch.track[3].pan);
  return;
 }
 h.is_kit=0;
 hv_reset(h,(unsigned)part,e16_part_model(part));
 Voice &v=h.v;
 v.tide_phase=e16_part_phase[part][0];v.tide2_phase=e16_part_phase[part][1];v.breath_phase=e16_part_phase[part][2];v.mellow_drift=e16_part_phase[part][3];
 /* fire(): the gate follows the part's mode (a step sequence on a model with an envelope holds it: Dreams' seq_gate) */
 h.held_gate=patch.sequence[part].enabled&&md_has_envelope(v.model);
 v.trigger=1;v.midi_gate=h.held_gate?1.f:0.f;v.target_note=pitch;v.note=pitch;v.velocity=velocity;v.active=1;
}

/* the voice pass: one voice, frames at 44.1 kHz. Reads the core, writes only h. */
int hv_render(HV &h,const e16_voice_ctl *ctl,float *L,float *R,unsigned frames){
 const unsigned off=ctl->start_offset<frames?ctl->start_offset:frames;
 memset(h.lr,0,sizeof(float)*2*frames);memset(h.send,0,sizeof(float)*frames);memset(h.dsend,0,sizeof(float)*frames);memset(h.rsend,0,sizeof(float)*frames);
 h.gsize_mod=h.gpos_mod=0;h.stamp=e16_piece;e16_sounded.store((uint32_t)e16_piece,std::memory_order_relaxed);
 int alive=h.v.active;
 if(h.is_kit)alive=kit_render(h,off,frames);
 else if(alive){
  if(h.held_gate&&ctl->gate<=0.f&&!h.released){h.v.midi_gate=-1;h.released=1;}
  h.v.note=h.v.target_note=ctl->pitch;
  stmlib::Random::state_ptr()=&h.rnd;
  float out[Q],aux[Q],tmp[Q],exc[Q];
  for(unsigned at=off;at<frames;){
   const unsigned n=frames-at<Q?frames-at:Q;
   const float block_ratio=n>32?n/32.0f:1.0f;
   const float slew25=n>32?.025f*block_ratio*(1-.0125f*(block_ratio-1)):.025f;
   const float slew40=n>32?.04f*block_ratio*(1-.02f*(block_ratio-1)):.04f;
   const float slew35=n>32?.035f*block_ratio*(1-.0175f*(block_ratio-1)):.035f;
   alive=hv_body(h,(unsigned)h.part,n,out,aux,tmp,exc,h.lr+2*at,h.send+at,h.dsend+at,h.rsend+at,e16_duck+at,e16_duck_identity,slew25,slew35,slew40);
   alive=alive&&h.v.active;
   at+=n;
  }
  stmlib::Random::state_ptr()=nullptr;
 }
 for(unsigned k=0;k<frames;k++){L[k]=h.lr[2*k];R[k]=h.lr[2*k+1];}
 return alive||ctl->gate>0.f;
}
/* a kit pad: kit_mix's loop for one sample voice */
int kit_render(HV &h,unsigned off,unsigned frames){
 md_track live_track;md_extension live_ext;const bool moving=creative_active();
 if(moving){live_track=patch.track[3];live_ext=patch.ext[3];creative_track(3,live_track,live_ext);}
 const md_track &t=moving?live_track:patch.track[3];const md_extension &e=moving?live_ext:patch.ext[3];
 float ds=unit(e.delay_send),rs=unit(e.reverb_send),master_send=unit(t.send),target=t.mute?0:unit(t.level)*expression[3];
 KitVoice &v=h.kit;int alive=0;
 for(unsigned k=off;k<frames;k++){
  float x=0;
  if(v.end&&v.pos<v.end){unsigned at=(unsigned)v.pos;float f=v.pos-at;
   int a,b;kit_pair(v,at,a,b);x=(a+(b-a)*f)*(1.f/2048.f);v.lp+=(x-v.lp)*v.cut;
   float attack=fminf(1.f,v.pos/16.f);x=v.lp*v.gain*v.env*attack;v.pos+=v.rate;v.env*=v.decay;
  }else v.end=0;
  if(!v.end){v.last*=.94f;if(fabsf(v.last)<1e-12f)v.last=0;x+=v.last;}else v.last=x;
  float sum=x,gs=x*unit(patch.kit.pads[v.pad].send);
  h.kit_amp+=(target-h.kit_amp)*.003f;h.kit_pan+=(unit(t.pan)-h.kit_pan)*.003f;
  sum*=h.kit_amp;gs*=h.kit_amp;
  h.lr[k*2]+=sum*(1-h.kit_pan);h.lr[k*2+1]+=sum*h.kit_pan;h.send[k]+=gs*master_send;h.dsend[k]+=sum*ds;h.rsend[k]+=sum*rs;
  alive=v.end||v.last!=0.f;
 }
 h.v.active=alive;
 return alive;
}

/* ---- the generator (block_begin, audio thread) --------------------------------------------------------------- */
/* the CLAP glue's note out (md_core.c), kept here: frame = block_pos inside this piece; one note per melodic part
 * (a new one ends the last), kit pads one per key; the note-off at the end of its gate */
struct E16Out { uint64_t at; int key, ch, on; float vel; };
E16Out e16_q[256];unsigned e16_qn=0;uint64_t e16_pos=0;   /* e16_pos: engine frames at this piece's start */

void e16_q_insert(const E16Out &e){
 if(e16_qn>=256)return;
 unsigned i=e16_qn;while(i&&e16_q[i-1].at>e.at){e16_q[i]=e16_q[i-1];i--;}
 e16_q[i]=e;e16_qn++;
}
void md_clap_note_out(unsigned track,int key,float velocity,float frames,unsigned frame){
 if(track>5u||e16_qn+2u>256u)return;
 const bool poly=track==3&&patch.kit.enabled;
 E16Out e{e16_pos+frame,key<0?0:key>127?127:key,(int)track,1,velocity<0?0:velocity>1?1:velocity};
 for(unsigned i=0;i<e16_qn;i++)
  if(!e16_q[i].on&&e16_q[i].ch==(int)track&&(!poly||e16_q[i].key==e.key)&&e16_q[i].at>e.at){
   E16Out o=e16_q[i];memmove(e16_q+i,e16_q+i+1,(e16_qn-i-1)*sizeof *e16_q);e16_qn--;o.at=e.at;e16_q_insert(o);break;
  }
 e16_q_insert(e);
 const uint64_t len=frames>=1.f?(uint64_t)ceilf(frames):1u;
 e.on=0;e.at+=len;e.vel=0;e16_q_insert(e);
}
void md_clap_block(){}
void e16_flush_notes(uint64_t at){for(unsigned i=0;i<e16_qn;i++){if(e16_q[i].on){memmove(e16_q+i,e16_q+i+1,(e16_qn-i-1)*sizeof *e16_q);e16_qn--;i--;}else if(e16_q[i].at>at)e16_q[i].at=at;}}

/* quantum()'s control half (no audio): links / drift, the admission guard, the Elements mode budget, the macro
 * smoothing, the duck envelope (per sample, for the voices) */
unsigned e16_at=0;                      /* frame of this piece being advanced */
void e16_control(unsigned n){
 creative_tick(n);
 if(quality_on()){const uint8_t *weight=admission_weight;
  unsigned cost=12;
  if(fx_active||patch.fx_level)cost+=10;if(patch.kit.enabled)cost+=12;
  for(unsigned j=0;j<(patch.kit.enabled?3u:6u);j++)if(!patch.track[j].mute&&patch.ext[j].warps)cost+=2;
  for(unsigned i=0;i<(patch.kit.enabled?3u:6u);i++)if(e16_part_active[i]||!patch.track[i].mute)cost+=weight[patch.track[i].model];
  if(cost>85){runtime_eco=true;stats.quality_reductions++;eco_settle();}
 }
 unsigned element_count=0;
 for(unsigned j=0;j<(patch.kit.enabled?3u:6u);j++)if(patch.track[j].model==MD_ELEMENTS&&(e16_part_active[j]||!patch.track[j].mute))element_count++;
 unsigned element_modes=element_count>1?16/element_count:(quality_on()?16:8);
 e16_element_modes=element_modes<2?2:element_modes;
 const float block_ratio=n>32?n/32.0f:1.0f;
 const float slew25=n>32?.025f*block_ratio*(1-.0125f*(block_ratio-1)):.025f;
 for(unsigned j=0;j<4;j++)smooth[j]+=(unit(drift_macro(j))-smooth[j])*slew25;
 float duckdec=1.0f-1.0f/(MD_RATE*(.04f+unit(patch.duck_release)*1.46f));
 if(duckenv==0.f)for(unsigned k=0;k<n&&e16_at+k<E16_PIECE;k++)e16_duck[e16_at+k]=1.f;   /* nothing ducks */
 else for(unsigned k=0;k<n&&e16_at+k<E16_PIECE;k++){e16_duck[e16_at+k]=1-duckenv*unit(patch.duck_amount)*.9f;duckenv*=duckdec;if(e16_duck[e16_at+k]!=1.f)e16_duck_identity=false;}
 stats.frames+=n;
}
/* md_render's loop without the audio: commands, the sequencer's steps and repeats, the clock watchdog */
void e16_advance(unsigned n){
 while(n){
  while(qread!=qwrite){Command e=queue[qread&63];apply(e);qread++;}
  unsigned z=n<Q?n:Q;
  if(playing){
   if(!clock_source&&untilstep<=0)tick();
   for(unsigned i=0;i<6;i++)if(repeats[i].remaining&&repeats[i].left<=0){
    if(!patch.track[i].mute&&SEQ_ON){fire(i,repeats[i].note,repeats[i].velocity);SEQ_OUT(i,repeats[i].note,repeats[i].velocity,repeats[i].spacing*.5f);}
    repeats[i].remaining--;repeats[i].left+=repeats[i].spacing;
   }
   unsigned to=(!clock_source&&untilstep>0)?(unsigned)ceilf(untilstep):0;if(to&&z>to)z=to;
   for(unsigned i=0;i<6;i++)if(repeats[i].remaining){to=(unsigned)ceilf(repeats[i].left);if(to&&z>to)z=to;}
  }
  if(playing){untilstep-=z;for(unsigned i=0;i<6;i++)if(repeats[i].remaining)repeats[i].left-=z;}
  if(clock_source&&playing){clock_age+=z;if(clock_age>MD_RATE*2){fill_state=0;journey_stop();playing=0;record_mode=0;record_note=record_step=-1;memset(repeats,0,sizeof repeats);}}
  e16_control(z);
  n-=z;e16_at+=z;block_pos=e16_at;
 }
}
/* EMBER16's transport as the firmware's USB clock (md_core.c clock_chunk, frame-exact): START on a bar line (the
 * first one at or after the transport starts), then 24 pulses a beat locked to the host's beat position. SWING: the
 * firmware swings only its own clock (an external clock is followed as it comes), so the instrument swings the pulses
 * it gives it: an odd 16th's six pulses start later by swing x half a step (Dreams' own law) and close up before the
 * next step */
int e16_tr_was=0,e16_tr_wait=0;double e16_start_beat=0;uint64_t e16_pulse_n=0;
int e16_seq_on=1;
double e16_pulse_beat(uint64_t n){
 const uint64_t step=n/6;const unsigned j=(unsigned)(n%6);
 const double d=(step&1)?3.0*unit(patch.swing):0.0;
 return e16_start_beat+((double)(step*6)+d+j*(6.0-d)/6.0)/24.0;
}
void e16_begin(const e16_block *b){
 e16_piece++;e16_at=0;block_pos=0;e16_duck_identity=true;
 const unsigned n=b->frames;e16_n=n;
 /* parts that sounded last piece: their LFO / breath / drift phases run (as Dreams' run while its voice is active) */
 for(int p=0;p<6;p++)if(e16_part_active[p]){
  e16_part_phase[p][0]+=n/(MD_RATE*(.5f+unit(patch.ext[p].tides_rate)*19.5f));if(e16_part_phase[p][0]>=1)e16_part_phase[p][0]-=1;
  if(unit(patch.motion.depth2[p])){e16_part_phase[p][1]+=n/(MD_RATE*(.5f+unit(patch.motion.rate2[p])*19.5f));if(e16_part_phase[p][1]>=1)e16_part_phase[p][1]-=1;}
  e16_part_phase[p][2]+=n/(MD_RATE*(7.0f+p*2.3f));if(e16_part_phase[p][2]>=1)e16_part_phase[p][2]-=1;
 }
 md_clap_seq_off=e16_seq_on?0:1;
 /* the tempo Dreams plays at is EMBER16's, from the first piece on (its step / gate / repeat lengths, Journeys,
  * Itinera fades: tempo_f()); Dreams' own estimate from the pulses would start from the Biome's stored tempo */
 if(b->tempo>1.0)clock_tempo=bound((int)(b->tempo+.5),30,220);
 /* clock events inside this piece: (frame, status) */
 unsigned ev_at[48];unsigned ev_st[48];unsigned ne=0;
 const double fpb=b->tempo>1.0?MD_RATE*60.0/b->tempo:0.0;           /* frames a beat */
 if(b->playing&&fpb>0){
  const double beat0=b->beat,beat1=beat0+n/fpb;
  if(!e16_tr_was)e16_tr_wait=1;
  if(e16_tr_wait){
   const double bar=beat0-4.0*floor(beat0/4.0);
   const double to=bar<1e-6?0.0:(4.0-bar)*fpb;                    /* frames to the bar line */
   if(to<n){const unsigned f=(unsigned)ceil(to-1e-9);ev_at[ne]=f;ev_st[ne++]=0xFA;e16_tr_wait=0;e16_start_beat=beat0+to/fpb;e16_pulse_n=0;}
  }
  if(!e16_tr_wait){
   if(e16_pulse_beat(e16_pulse_n)<beat0-1.0/12.0||e16_pulse_beat(e16_pulse_n)>beat1+1.0/12.0){   /* a jump: in step again */
    if(beat0<e16_start_beat)e16_start_beat-=4.0*ceil((e16_start_beat-beat0)/4.0);   /* (back before the start: whole bars earlier) */
    const double k=floor((beat0-e16_start_beat)*24.0);e16_pulse_n=k<0?0:(uint64_t)k;
    while(e16_pulse_beat(e16_pulse_n)<beat0)e16_pulse_n++;
   }
   while(ne<48){const double t=e16_pulse_beat(e16_pulse_n);if(t>=beat1)break;const double f=(t-beat0)*fpb;
    ev_at[ne]=f<0?0:(unsigned)ceil(f-1e-9);if(ev_at[ne]>=n)break;ev_st[ne++]=0xF8;e16_pulse_n++;}
  }
 }else if(!b->playing&&e16_tr_was){ev_at[ne]=0;ev_st[ne++]=0xFC;e16_tr_wait=0;}
 e16_tr_was=b->playing?1:0;
 e16_pos=b->frame_counter;
 unsigned at=0;
 for(unsigned i=0;i<ne;i++){if(ev_at[i]>at){e16_advance(ev_at[i]-at);at=ev_at[i];}block_pos=at;md_midi(ev_st[i],0,0,0);if(ev_st[i]==0xFC)e16_flush_notes(e16_pos+at);}
 if(n>at)e16_advance(n-at);
 /* the notes due in this piece, in time order */
 e16_emitting=1;
 while(e16_qn&&e16_q[0].at<e16_pos+n){
  const E16Out e=e16_q[0];memmove(e16_q,e16_q+1,(e16_qn-1)*sizeof *e16_q);e16_qn--;
  b->emit_note(b->host_ctx,(uint32_t)(e.at>e16_pos?e.at-e16_pos:0),e.key,e.vel,e.on,e.ch);
 }
 e16_emitting=0;
}
/* the sequencer's own trigger of Dreams' voices: the instrument plays EMBER16 voices instead (hv_start) */
void fire(unsigned,float,float){}
void kit_fire(unsigned,float){}
