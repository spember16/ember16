#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# DREAMS engine (EMBER16): the per-voice render of the host's voices, made from Dreams' own code (gen/md_core_class.h,
# itself made by wrap_core.py) so the arithmetic stays the CLAP port's. Dreams renders its six track voices in one loop
# (quantum) that also writes engine-wide state; EMBER16 renders each voice on its own, on any core, concurrently. So:
#   - the loop body for one track becomes `hv_body(HV&, part, ...)`: the track's Voice and its per-track arrays
#     (Elements exciter, Cedar state, vintage drift, quiet counter, noise word) are the HOST VOICE's (HV);
#   - mix_voice becomes mix_voice_hv: the track peak, quiet counter and non-finite count are the voice's; Journey fades
#     (never started in the instrument) are off; the dry + three send buses are the voice's own tiles (summed by
#     shared_render in voice-slot order);
#   - cedar_render becomes cedar_render_hv (its state passed in), skin_render skin_render_hv (the voice's noise word).
# Audited (2026-12-21): every other function the voice path calls only reads the core (tools/../docs/ENGINES.md 8.3).
# Every replacement must apply exactly as many times as listed, or the script stops (upstream changed: look again).
# usage: make_voice.py gen/md_core_class.h gen/md_voice_hv.inc
import re, sys
src, dst = sys.argv[1], sys.argv[2]
t = open(src, encoding='utf-8').read()

def grab(start_re, text):
    m = re.search(start_re, text, flags=re.M)
    if not m: sys.exit('make_voice: not found: ' + start_re)
    i = text.index('{', m.end() - 1) if text[m.end() - 1] != '{' else m.end() - 1
    d, k = 0, i
    while True:
        c = text[k]
        if c == '{': d += 1
        elif c == '}':
            d -= 1
            if d == 0: return text[m.start():k + 1]
        k += 1

def sub(s, old, new, count=1):
    c = s.count(old)
    if c != count: sys.exit('make_voice: %r found %d times, expected %d' % (old[:70], c, count))
    return s.replace(old, new)

# ---- the voice loop body of quantum ----
q = grab(r"^void quantum\(float \*lr,unsigned n\s*\)\s*\{", t)
a = q.index('  md_track dynamic_track;md_extension dynamic_ext;')
b = q.index('  PT_ADD(acc_voice[i],vt);')
body = q[a:b]
body = sub(body, 'const bool moving=moving_quantum;', 'const bool moving=creative_active();')
body = sub(body, 'Voice &v=voices[i];', 'Voice &v=h.v;')
body = sub(body, 'if(!v.active){stats.skipped_quanta++;continue;}stats.voice_quanta++;source_active=true;PT_START(vt);',
           'if(!v.active)return 0;')
body = sub(body, 'note_touch[i]!=0', 'false')
body = sub(body, 'note_touch[i]', '0.f', 3)
body = sub(body, '  bend_smooth[i]+=(bend[i]-bend_smooth[i])*slew40;\n', '')
body = sub(body, 'float played_note=v.note+bend_smooth[i];', 'float played_note=v.note;')
body = sub(body, 'random_word(vint_rng)', 'random_word(h.vint_rng)', 2)
for nm in ('vint_wait', 'vint_target', 'vint_off'):
    body = body.replace(nm + '[i]', 'h.' + nm)
body = sub(body, 'element_strike[i]', 'h.strike')
body = sub(body, 'ELEMENT_BODY(i)', 'h.v.engine.elements')
body = sub(body, 'cedar_render(i,v,', 'cedar_render_hv(h.cedar,v,', 2)
body = sub(body, 'random_word(cedar_state[i].rng)', 'random_word(h.cedar.rng)')
body = sub(body, 'noise()', 'hv_noise(h)', 2)
body = sub(body, 'skin_render(v,', 'skin_render_hv(h,v,')
body = sub(body, 'grain_size_mod+=', 'h.gsize_mod+=', 2)
body = sub(body, 'grain_pos_mod+=', 'h.gpos_mod+=', 2)
body = sub(body, 'seq_gate[i]>0&&seq_gate[i]<n?(unsigned)ceilf(seq_gate[i]):n', 'n')
body = sub(body, 'if(itinera.active){', 'if(false){')
body = sub(body, 'mix_voice(v,t,i,n,out,aux,lr,send,delay_send,room_send,duck,', 'mix_voice_hv(h,v,t,i,n,out,aux,lr,send,delay_send,room_send,duck,')
body = sub(body, 'body.set_resolution(element_modes);', 'body.set_resolution(e16_element_modes);')
for bad in ('voices[', 'stats.', 'seq_gate', 'voice_quiet', 'cedar_state', 'element_strike', 'note_touch'):
    if bad in body: sys.exit('make_voice: core state left in the voice body: ' + bad)
# the model the voice was made for (its engine union member) is the one it renders
body = sub(body, "md_track &t=moving?dynamic_track:patch.track[i];",
           "md_track hv_track=moving?dynamic_track:patch.track[i];e16_voice_track(h,hv_track);md_track &t=hv_track;")
body = sub(body, "const md_extension &e=moving?dynamic_ext:patch.ext[i];",
           "const md_extension &e=moving?dynamic_ext:patch.ext[i];(void)e;")

hv_body = ('/* the voice loop body of quantum() for one host voice: track i = the voice\'s PART (generated, make_voice.py) */\n'
           'int hv_body(HV &h,unsigned i,unsigned n,float (&out)[Q],float (&aux)[Q],float (&tmp)[Q],float (&exc)[Q],float *lr,float *send,float *delay_send,\n'
           ' float *room_send,const float *duck,bool duck_identity,float slew25,float slew35,float slew40){\n'
           ' (void)slew25;\n' + body + ' return 1;\n}\n')

# ---- mix_voice ----
mv = grab(r'^MD_HOT_RAM void mix_voice\(Voice &v,', t)
mv = sub(mv, 'MD_HOT_RAM void mix_voice(Voice &v,', 'MD_HOT_RAM void mix_voice_hv(HV &h,Voice &v,')
mv = sub(mv, 'stats.track_peak[i]', 'h.peak', 2)
mv = sub(mv, 'stats.nonfinite++', 'h.nonfinite++', 3)
mv = sub(mv, 'voice_quiet[i]', 'h.quiet', 5)
mv = sub(mv, 'journey_prepared&&(journey_fade_mask&(1u<<i))', 'false')
for bad in ('voices[', 'stats.', 'voice_quiet', 'journey_prepared'):
    if bad in mv: sys.exit('make_voice: core state left in mix_voice: ' + bad)

# ---- cedar_render ----
cr = grab(r'^void cedar_render\(unsigned i,Voice &v,', t)
cr = sub(cr, 'void cedar_render(unsigned i,Voice &v,', 'void cedar_render_hv(CedarState &s,Voice &v,')
cr = sub(cr, ' CedarState &s=cedar_state[i];\n', '')
cr = cr.replace('CEDAR_LINE(v,i)', '((v).engine.cedar.s)')
if 'cedar_state' in cr or '[i]' in cr: sys.exit('make_voice: core state left in cedar_render')

# ---- [optaudio] mix_voice's tile in NEON: the slews first (their own recurrences, in order), then four samples at a time.
# Taken only where the sample loops below would do exactly these sums: finite samples, no LPG level, no ring warp, no scene fade.
mv = sub(mv, '  if(n&&settled){\n', """#ifdef MD_VOICE_NEON
  if(n&&n<=64&&tile_finite&&!lpg_filter&&!journey_fading&&mix_warp_smooth<=.000001f&&warp_target<=.000001f&&warp_next<=.000001f
     &&scene_step==0.f&&scene_gain==1.f){
   float ga[64],gp[64],gf[64],gx[64],gs[64],gd[64],gr[64];
   if(settled){
    mix_fade=fade_next;mix_warp_smooth=warp_next;mix_expression_smooth=expression_next;
    mix_grain_send_smooth=grain_next;mix_delay_send_smooth=delay_next;mix_reverb_send_smooth=room_next;
    for(unsigned k=0;k<n;k++){mix_amp+=(target-mix_amp)*.004f;mix_lpg*=dec;mix_pan_smooth+=(pan-mix_pan_smooth)*.003f;ga[k]=mix_amp;gp[k]=mix_pan_smooth;}
   }else for(unsigned k=0;k<n;k++){
    mix_amp+=(target-mix_amp)*.004f;mix_fade+=(1-mix_fade)*.004f;mix_lpg*=dec;
    mix_warp_smooth+=(warp_target-mix_warp_smooth)*.002f;
    mix_expression_smooth+=(expr-mix_expression_smooth)*.003f;mix_pan_smooth+=(pan-mix_pan_smooth)*.003f;
    mix_grain_send_smooth+=(sendlevel-mix_grain_send_smooth)*.002f;mix_delay_send_smooth+=(ds-mix_delay_send_smooth)*.002f;mix_reverb_send_smooth+=(rs-mix_reverb_send_smooth)*.002f;
    ga[k]=mix_amp;gf[k]=mix_fade;gx[k]=mix_expression_smooth;gp[k]=mix_pan_smooth;gs[k]=mix_grain_send_smooth;gd[k]=mix_delay_send_smooth;gr[k]=mix_reverb_send_smooth;
   }
   const float32x4_t one=vdupq_n_f32(1.f);float32x4_t vf=vdupq_n_f32(mix_fade),vx=vdupq_n_f32(mix_expression_smooth),vs=vdupq_n_f32(mix_grain_send_smooth),vd=vdupq_n_f32(mix_delay_send_smooth),vr=vdupq_n_f32(mix_reverb_send_smooth);
   unsigned k=0;
   for(;k+4<=n;k+=4){
    if(!settled){vf=vld1q_f32(gf+k);vx=vld1q_f32(gx+k);vs=vld1q_f32(gs+k);vd=vld1q_f32(gd+k);vr=vld1q_f32(gr+k);}
    float32x4_t x=vmulq_f32(vmulq_f32(vmulq_f32(vld1q_f32(out+k),vld1q_f32(ga+k)),vf),vx);
    if(duck_this_voice)x=vmulq_f32(x,vld1q_f32(duck+k));
    vst1q_f32(peak_buf+k,x);
    const float32x4_t p=vld1q_f32(gp+k);float32x4x2_t o=vld2q_f32(lr+2*k);
    o.val[0]=vaddq_f32(o.val[0],vmulq_f32(x,vsubq_f32(one,p)));o.val[1]=vaddq_f32(o.val[1],vmulq_f32(x,p));
    vst2q_f32(lr+2*k,o);
    vst1q_f32(send+k,vaddq_f32(vld1q_f32(send+k),vmulq_f32(x,vs)));
    vst1q_f32(delay_send+k,vaddq_f32(vld1q_f32(delay_send+k),vmulq_f32(x,vd)));
    vst1q_f32(room_send+k,vaddq_f32(vld1q_f32(room_send+k),vmulq_f32(x,vr)));
   }
   for(;k<n;k++){
    float x=out[k]*ga[k]*(settled?mix_fade:gf[k])*(settled?mix_expression_smooth:gx[k]);if(duck_this_voice)x*=duck[k];
    peak_buf[k]=x;
    lr[2*k]+=x*(1-gp[k]);lr[2*k+1]+=x*gp[k];
    send[k]+=x*(settled?mix_grain_send_smooth:gs[k]);delay_send[k]+=x*(settled?mix_delay_send_smooth:gd[k]);room_send[k]+=x*(settled?mix_reverb_send_smooth:gr[k]);
   }
  }else
#endif
  if(n&&settled){
""")

# ---- skin_render -> skin_render_hv (its contact noise: the voice's noise word, not Dreams' shared one) ----
sk = grab(r'^void skin_render\(Voice &v,', t)
sk = sub(sk, 'void skin_render(Voice &v,', 'void skin_render_hv(HV &h,Voice &v,')
sk = sub(sk, 'noise()', 'hv_noise(h)')

# ---- reset_voice -> hv_reset (a host voice made for one part and model) ----
rv = grab(r'^void reset_voice\(unsigned i\)\s*\{', t)
rv = sub(rv, 'void reset_voice(unsigned i) {', 'void hv_reset(HV &h,unsigned i,int hv_model) {')
rv = sub(rv, ' voice_quiet[i]=0;\n', ' h.quiet=0;\n')
rv = sub(rv, ' sequence_head[i]=0;sequence_hit&=~(1u<<i);\n', '')
rv = sub(rv, ' note_touch[i]=0;\n', '')
rv = sub(rv, 'destroy_voice_engine(i);', 'hv_destroy(h);')
rv = sub(rv, 'Voice *v=new (&voices[i]) Voice();', 'Voice *v=new (&h.v) Voice();')
rv = sub(rv, 'const int model=patch.track[i].model;', 'const int model=hv_model;')
rv = sub(rv, ')voice_engine_live|=(uint8_t)(1u<<i);', ')h.live=1;')
rv = sub(rv, 'held[i]=held_port[i]=-1;sustain[i]=0;bend[i]=bend_smooth[i]=0;bend_wheel[i]=8192;expression[i]=1;bend_port[i]=expression_port[i]=sustain_port[i]=-1;', '')
rv = sub(rv, 'v->model=patch.track[i].model;', 'v->model=model;')
rv = rv.replace('ELEMENT_BODY(i)', 'h.v.engine.elements').replace('element_strike[i]', 'h.strike')
rv = sub(rv, 'cedar_reset(i);', '{memset(&h.cedar,0,sizeof h.cedar);h.cedar.rng=0x9e3779b9u^(patch.seed+i*7919u);}')
rv = sub(rv, 'cedar_state[i].rng', 'h.cedar.rng')
rv = sub(rv, ' repeats[i].remaining=0;\n', '')
for bad in ('voices[', 'voice_quiet', 'cedar_state', 'element_strike', '[i]'):
    if bad in rv.replace('patch.track[i]', ''): sys.exit('make_voice: core state left in reset_voice: ' + bad)

# ---- the effects after the voice loop -> fx_tail (shared_render, INTERNAL) ----
c = q.index(' kit_scene_gain=1.f;kit_scene_step=0.f;')
d = q.index(' stats.frames+=n;')
fx = q[c:d]
fx = sub(fx, 'if(itinera.active&&patch.kit.enabled){', 'if(false){')
fxt = ('/* the effects after quantum()\'s voice loop (generated): the summed voices in lr, their summed sends */\n'
       'void fx_tail(float *lr,unsigned n,float *send,float *delay_send,float *room_send,const float *duck,float grain_size_mod,\n'
       ' float grain_pos_mod,bool source_active){\n'
       ' float grainrate=stmlib::SemitonesToRatio((float)patch.grain_pitch)*(patch.reverse?-1:1);\n'
       ' float fb=unit(patch.feedback);\n' + fx + '}\n')

open(dst, 'w', encoding='utf-8').write('/* GENERATED by Engines/dreams/tools/make_voice.py from gen/md_core_class.h: do not edit. GPL-3.0-only. */\n'
                                       + mv + '\n' + cr + '\n' + sk + '\n' + rv + '\n' + hv_body + '\n' + fxt)
sys.stderr.write('make_voice: hv_body %d lines, mix_voice_hv %d, cedar_render_hv %d\n' % (hv_body.count('\n'), mv.count('\n'), cr.count('\n')))
