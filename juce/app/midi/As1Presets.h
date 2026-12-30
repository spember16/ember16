// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 the EMBER16 authors
// [miditracks] TORAIZ AS-1 factory program names (banks F1..F5, programs P01..P99), as stock 1.60 shows them in the
// PROGRAM CHANGE list ("F2 P01 LD JustifiedAncient") and after MIDI CH.n on the hub. Read from the stock table built in
#pragma once

namespace as1presets
{
inline const char* name (int bank, int program)     // bank 0..9 (U1..U5, F1..F5), program 0..98; "" = none
{
    static const char* const f[495] = {
    // F1
    "BA Pro-One", "LD Feels So Good", "BA 3:03 AM", "LD Empty House", "BA Derpy Donk", "AR Anxious Arp",
    "LD Big Raw Lead", "LD Eighty Core", "LD Anthem Beams", "ST Veldt-Orch", "LD Hard Industry", "BA Partytime Bass",
    "PD PressPlay", "BA Batt PWM Stabs", "BA FrogParty", "BA Heavy Stepper", "P16 AR 80's Suspense",
    "BR Brass Echoes", "LD PulseWitlessMod", "LD Rood Raw Lead", "LD Clean Lead", "BA Boa Bass", "PD Slider Removes",
    "AR Metro Arpeggio", "LD Atwater Punk", "BA Funky Chop", "LD Zow Lead", "AR Thin Echoes", "LD Cartridge Lead",
    "BA Plucked Synth", "LD PastelJazzLead", "BA Beefy Deacon", "LD NuElectricFriend", "AR Simpulse",
    "BA 70s Clav Bass", "LD WavyAttackSyn", "SN Spercussion", "AR SoftArpeggio", "LD Slider Sync", "PD Filtronics",
    "BA Squirter", "FX Smothered Hope", "LD PluckedSonar", "BD 8 0 8", "LD Sierras", "BA Dirty Drones",
    "BA SliderBox", "AR Pinging Shuffle", "FX Noisy Horror", "LD Fat PW", "FX P5 51", "HH Cheap Hats", "BA BassX",
    "LD House Trax", "BR BrassyPioneer", "FX TrillSpace", "AR Tiny EP", "BA Buzzie Bass", "FX P5 55",
    "LD Busted Squares", "PD Pond Drop Pad", "LD NharmonicLead", "AR RndDrumBlips", "TM Deep Drum", "BA SpyMovie",
    "BA BlueTube Splat", "PD Buchla Style", "AR Tin Man", "LD Big Glider", "BA CatPeeple", "FX Spring Bells",
    "BA Ramped Pulse", "LD MedEvil", "AR TinnitusArp", "FX Vari Blips", "BA Mako Bass", "HH Instant Intro",
    "AR Krafted Klick", "FX Metal Field", "BA Utilibass", "LD Prof Pluck", "AR Vesuvius", "PD Krafty",
    "BA D((o))((o))m", "LD WarmSpace", "LD Thin Sqre Trill", "BA Soft Lead Bass", "BA Cabinet E Bass",
    "AR DataDrumSeq", "LD 1 9 7X", "BR Horn Stabs", "PD Is It Finished?", "BA Phattie Bass", "AR Nylon Pluck",
    "LD Burny's Blaster", "LD Mass Effect", "LD Fusion Lead", "HH Phasing Hat", "LD Band Saw Lead",
    // F2
    "LD JustifiedAncient", "LD Cascade", "LD Thick AS-1", "BA Shimmertrill", "BA Street Pulse", "LD Rails",
    "AR SawPeggio", "BA SourceOrdBass", "FX AS Sprites", "PD Sizzling Sweep", "BA Eighties Bass", "AR PW '79",
    "BA Durtbomb", "BA DarkOctBass", "LD Cindy's Coat", "LD VibroTrax", "AR SparklPeggio", "BA Skwaah! AT",
    "LDDreamsComeTru", "PD DoikWahh", "BA WheeDooo Bass", "FX Space Marimba", "LD Dream Synth", "AR XXL Mutante",
    "BA FM Bass1", "LD P5 36", "BA Terminator Seq", "FX Take It Up", "AR ShortString Arp", "LD BetaSax",
    "BA 2Transistor", "LD Song Square", "GT Cheap Gtr Pluck", "BA Funklavelectro", "AR Thin Wire Arp",
    "LD Bath Tine", "PD S U R V I V 0 R", "BA Twi-ZoneBass", "PD Etherical", "U1 P99 PD Low Doom S",
    "LD Pro Uno Lead", "FX For The Birds", "LD RndSyncLease", "AR SequePulse", "BA Herr X", "LD Ancient Organ",
    "LD Synth on Wheels", "AR StruckBridge", "BA Qknox Bass", "FX DataBender", "AR ElektroBanjo", "BA SliderRootKey",
    "LD Wah!", "AR FMarp", "FX PhoneyRepeater", "PD P5 43", "LD SimpleZow", "BA FM Sync", "BA PortagePlucks",
    "AR BugsChewingArp", "BA Under Tow", "LD Proover", "LD Lonely Phases", "AR RainCatch", "PD Basic Uno 60",
    "BA NiceWetPluck", "LD Lazy Slippy", "FX AssemblyLine", "BR Love&Brass", "FX ChooChooWoo", "PD P5 45",
    "LD DeepSyncLead", "FX BigBell", "AR Bizzare Things", "FX Funkazooka", "BA sBassEcho", "BA LizardBass",
    "LD BigBrightLead", "BA Distro Bass", "BA Dowowowow", "PD SlowS&HPad", "AR Voltaire", "DR Bassixteen",
    "BA Bass Matter", "AR Plex Stepper", "BA 10sions", "LD Start Me Up", "BA WalkOnTheBeach", "AR Clanking",
    "TM Electric Tom", "AR Mad Hatter", "BD Kick'n", "SN Little Snare", "DR Breezy Bongo", "BA RubberPans",
    "AR Metallic Slider", "DR 2WayFM Balibell", "TM LoAir", "PD Quasars",
    // F3
    "BA Synthyvale", "BA Panopticon", "LDAnalogHouseOrg", "LD Mirror Ball Lead", "LD SynthNoiseDrips",
    "LD Sloppy Oxy", "LD TrillyLead", "BA Thick Bass", "ST Old String", "LD Fanfare5ths", "LD EvoSync",
    "LD Cloud Machine", "PD SquaresInSpace", "LD Pitchy Synth", "BA Dark Rez S", "AR DustyPloinky",
    "AR Crocketts Arp", "LD Tracer", "PD EtherialString", "BA Swarm Bass", "LD Turtle Beach", "LD Eclectic Party",
    "LD Grand Deus", "BAUndrDaThundr", "AR GlssyFltrSweep", "BA Bass Arts", "PD Monopad", "LD Loose Change",
    "LD Little House", "BA Richard H Seq", "GT P5 33", "AR Knocking ARP", "LD Distrezor", "PD Dotted Lines",
    "BA V Bass", "LD Synthetic Metal", "AR HP Arp", "LD Clavi - Synth", "BA Speed Operator", "LD Therevibe",
    "LD SnarlSync", "FX Cuts Crystals", "BA Bronto Bass", "BA TeslaTinkerToy", "PD Dream Pad", "LD Dirty Slide",
    "LD CrunchyWubbles", "FX Waterlogue", "BA P5 13", "LD Hard FM", "BA Purrrr Bass", "LD Dusty Neon Lead",
    "FX Magnetic Lazers", "LD InvadingBeez", "AR One2MnyRhythm", "BA Big Sub", "AR WhatDidIThink ?", "BA Velorezz",
    "PD Stubbled", "AR SlidingScaleDust", "BA FM Bass2", "LD SinisterSyncSlide", "LD ResoRinger", "BA Cinequence",
    "LD Raspy Lead", "LD P5 35", "BA No Idea", "FX Alien Mesmer", "BA FM Bass", "LD P5 16", "LD Nasty Rez Lead",
    "AR E - Piano - ish", "LD Welcome Back!", "BA Dirty 8's", "DR Metal Percs", "TM SynDrumrArp", "LD P5 17",
    "DR FM PlunkrDrums", "AR Broken Machine", "LD Kem Doubt", "BA Roman Rolandski", "BA Bon's Bass",
    "PD Ridley Blast", "BA Sub - Merged", "AR Marzipan Seq", "LD Pollead", "BA MudButt", "AR Bad Self",
    "LD Hard Synth", "BA Overtone Bass", "DR Tempani", "BA ResComp1", "BD Low Rent Kick", "AR Metalic Thing",
    "BA S&H Grinder", "LD Not Quite Right", "PD Metallizer", "BA Grouchy", "BA Buzz Bomb",
    // F4
    "LD Ragged Lead", "LD Sevin Hevin", "BA BoinkBass", "LD Slide Shifter", "BA Acid RE - Flux", "AR ReedyArpeggio",
    "PD Wavetableu", "LD GlimmerLead", "BABassWindscreen", "LD Useful Lead", "AR Red's Not Dead!", "LD Leed",
    "BA GreeseBeese", "GT Phisolation", "LD Syncing", "LD 1 String Samurai", "LD Moody Lead", "AR WhappyBrass",
    "BA OrangeNitemare", "BR J - Wire Brass", "LD Woody Pianetta", "LD Transistor Org", "BA Cold Waver",
    "LD Hisstemic", "BA Wobbulatorizer", "AR Rudepeggio", "BA Analogics", "BA FEmmy", "BA Baumann Bass", "LD Biggie",
    "LD Gleeding Edge", "AR Tiny Arp", "PD Holstian Orbs", "LD Smooth Wurl", "BA ThickyLakeBass",
    "ST FaseSnotString", "BA Wobullizer", "VX Aah!", "BA SludgeFoot", "AR Strangers", "PD Eccentrical", "LD HP Lead",
    "BA Just Like Bass", "BR Regal Brass", "BAFazed&Confused", "LD Grunge Lead", "PD Older Machine",
    "BR Plucky Clav", "AR HollowGram", "LD Headland", "LD Clark Lead", "LD ProcessedPluck", "LD Fonky Box",
    "BA Eleven's Bass", "LD PlunkoOrgan", "LD Barcode", "LD GrindyPianots", "LD How Rudde", "BA Cyber Funk",
    "FXDestructedPulse", "LD HorrorThingz", "BA VintageBass", "AR FlutteringFilters", "LD WideFurryLead",
    "LD Strange Age", "DR PitchyPercussion", "FX WormWah", "BA BipBapBass", "LD Planet Juno", "AR RubberMallets",
    "DR Reso Drum", "PD Epic Sync", "LD Nervousring", "BA Gow", "HH Hi Hat", "AR Grand Master", "LD Flutter",
    "LD Mr.Squeaps", "BA Pass the Bass", "AR Melting Slowly", "LD Old Fuzzy", "FX Sample & Grit", "BR P5 11",
    "BA Gowpalace", "BD Processed Kick", "AR MechTiming", "DR DampWoodblock", "BA Mirror Bass", "DR Steel Ribbons",
    "LD Transom", "AR ArcPeggio", "FX GalactixBlast", "FX Moly - Mod", "LD Shiloh", "LD MachineMusic",
    "AR Tinker Factory", "LD FluStir", "LD Flex Lead", "AR Aeon Arp",
    // F5
    "LD HollowWords", "LD Air Organ", "BA RezzBuzz", "AR SpacePants", "LD Whovian Slide", "LD SoStacked",
    "BA Gargle Bass", "LD Nick PWM", "LD ZibbleZabble", "AR BubblyBomb", "ST Stringee", "BA Square Power",
    "BA Rachine", "BA BoxicMat5ram", "LD Elation Chords", "BA SeqPlaySlide", "ST At the Gates", "LD AT Bendy Lead",
    "PD Jaso  One", "AR Baila Italo Arp", "LD Snarl", "BA Hard Knox", "LD Ooowoah", "AR Duran Duarp",
    "BA Thin Wide Bass", "LD WateryPhase", "BR Brassics", "DR Drummffs!!", "LD F'WhipperSnap", "AR Cute Arp",
    "BA D.A.F.SEQ", "LD ChemiklMothers", "BA Sluggo Synth", "AR Animator Lead", "VX Little Robot", "BA InhaledBass",
    "LD OldRecordPad", "LD Dirty Womper", "AR Ion83", "FX Lost Coast", "BA BassAssembly", "BA Plinky's Bat",
    "AR WrongTrousers", "BA ResistanceBass", "LD T8 Piano", "BA Aggro Bass", "BD NervousKick", "FX Broken Bells",
    "BA AutoSeeker", "DR Sonar Drums", "BA Afro Phuturism", "AR Tesseract", "LD 8BitGameMelody", "LD Mercury Poly",
    "BA Funky Lil AS1", "PD Electrokalimba", "AR Basic Arp", "FX Spiral Winds", "PD ComplexWave", "LD 5th House",
    "LD OrbitalCarWash", "AR Amiga Chop", "LD Unclean Lead", "BA Bass 2 Da Boan", "LD Toy Speaker", "LD Nova Lead",
    "AR Bowen's Arp", "PD Space Program", "LD Hugo There", "LD Sloppy Slap", "BA Slam Bass", "AR Dream Scape",
    "FX Brainscanners", "BA Vince Please", "PD Flutter", "LD HappyCamper", "AR BuchlaSteam", "LD Twinkler",
    "PD PostalPings", "BA Portable D Bass", "LD BW Lead", "AR High Roller", "BA Noice Bass", "LD Bowed VCOs",
    "BA Basss Dance", "BA Moist Bass", "AR Henry Twinkler", "LD All Purpose Sync", "LD AT Harmonics",
    "LD Skinny Lead", "BA Retro Bass", "AR HappySpoons", "BA Chors&RM Bass", "BA Seventies Bass", "BA Harsh RM Bass",
    "AR BubblePerc", "LD Prog Lead Dude", "LD Unlikely Release", "It's a Prophet...!",
    };
    return bank >= 5 && bank < 10 && program >= 0 && program < 99 ? f[(bank - 5) * 99 + program] : "";
}
inline const char* bankName (int bank) { static const char* b[10] { "U1", "U2", "U3", "U4", "U5", "F1", "F2", "F3", "F4", "F5" }; return b[bank >= 0 && bank < 10 ? bank : 0]; }
}
