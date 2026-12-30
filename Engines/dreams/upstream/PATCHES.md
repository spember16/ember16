# Changes to the upstream code (GPL-3.0 section 5a)

Source: the Mutable Dreams CLAP port's tree (~/code/sp16-plugins/mutable-dreams-clap, 2.5.0-ember16.4): its
`vendor/mutable-dreams/app/dsp` and `app/third_party` (Mutable Dreams 2.5, commit 473862a, with the port's changes
under `MD_CLAP_NOTES` and `MD_EMBER16_OPT`, listed in that port's README) and its `src/md_svf_bank.h`. Only what the
engine compiles is used (app/dsp, the Plaits / Rings / Elements / stmlib units named in build.sh).

1. `app/third_party/stmlib/utils/random.h`: stmlib::Random's word is read through an initial-exec thread-local pointer
   (the rendering voice's own word; null = the original global), as Engines/plaits/upstream/PATCHES.md: EMBER16 renders
   voices on several cores at once.
2. No hand edits to dreams.cpp. The engine uses two GENERATED files (tools/, run by build.sh):
   - `gen/md_core_class.h` (tools/wrap_core.py): dreams.cpp with its .inc files, its configuration resolved by
     unifdef (the CLAP port's: PLAT_HOST, MD_CLAP_NOTES, MD_ENGINE_UNION, MD_ELEMENTS_BODY_UNION, MD_EMBER16_OPT; no FM-1
     device / worker / profiler paths), made into one class `MdCore` (file-scope state -> members) so each instrument
     has its own; `md_far(&f)(...)` -> `f(...)`; room_decay_for's one-entry cache recomputed; the sequencer's fire() /
     kit_fire() renamed fire_dreams / kit_fire_dreams (the engine's no-op fire / kit_fire take their place: EMBER16's
     voices play the notes).
   - `gen/md_voice_hv.inc` (tools/make_voice.py): quantum()'s voice loop body, mix_voice, cedar_render and reset_voice
     for one EMBER16 voice (its own Voice, Elements exciter, Cedar state, vintage drift, quiet counter, noise word,
     send tiles), and the effects after the voice loop (fx_tail). Every replacement is counted; the script stops when
     upstream no longer matches.

3. dreams-screen: `upstream/screen/` holds the CLAP port's md_scene.c / md_scene_table.inc / md_scene.h / md_windows.inc
   and fm1-base's gfx.c + the generated felucca_font.h, all unchanged. `screen/dreams_screen.cc` is md_windows.inc made
   into one class per instrument (its file statics are members, its pixel layers allocated while the screen is open),
   reading the instrument through a snapshot (see its header comment for what else changed); `screen/dreams_text.c`
   wraps gfx.c's text into alpha masks (as the CLAP's mc_text did).
