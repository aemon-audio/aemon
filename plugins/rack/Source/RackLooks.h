// Aemon Rack: the twelve looks. Each is made of the stages' own style presets, with the sends, where the six words start and which
// agreements are on. Style names only, never artists, labels or products. AGPL-3.0-or-later.
#pragma once

namespace rack
{
    inline const std::vector<Look>& looks()
    {
        // a stage of the path: its kind and the start of its preset's name. The Saturation runs at 2x oversampling in the looks (8x alone):
        // a quarter of one core is the bar for the whole vocal chain
        auto st = [] (const char* kind, const char* preset) { return LookStage { kind, preset, {} }; };
        static const std::vector<Look> all = [&]
        {
            std::vector<Look> v;
            auto add = [&] (const char* name, const char* sentence, std::vector<LookStage> path, LookStage echo, LookStage space, float s1, float s2, float feed,
                            std::array<float, numWords> words, std::array<bool, numAgreements> agree, float rise)
            {
                Look l; l.name = name; l.sentence = sentence; l.path = std::move (path); l.echo = std::move (echo); l.space = std::move (space);
                l.send1 = s1; l.send2 = s2; l.feed = feed; l.rise = rise;
                for (int i = 0; i < numWords; ++i) l.words[i] = words[(size_t) i];
                for (int i = 0; i < numAgreements; ++i) l.agree[i] = agree[(size_t) i];
                v.push_back (std::move (l));
            };
            add ("Trap lead", "Close and bright, held firmly, a quarter echo under the words and a tight plate, dry while the words play.",
                 { st ("tune", "Trap lead"), st ("rider", "Trap lead"), st ("eq", "Trap lead"), st ("deesser", "Trap lead"), st ("comp", "Trap lead"),
                   LookStage { "saturation", "Trap lead", { { "os", 1.0f } } }, st ("limiter", "Rap vocal bus") },
                 st ("delay", "Trap lead"), st ("reverb", "Trap lead on a send"), -14, -16, -60, { 0, 20, 10, 0, 0, 0 }, { true, true, true }, 4.13f);
            add ("Trap ad-libs", "Small, thin and wide around the lead, flat and loud, echoes thrown left and right.",
                 { st ("tune", "Trap lead"), st ("rider", "Trap ad-libs"), st ("eq", "Trap ad-libs"), st ("deesser", "Trap ad-libs"), st ("comp", "Trap lead"),
                   st ("imager", "Trap ad-libs"), st ("limiter", "Rap vocal bus") },
                 st ("delay", "Trap ad-libs"), st ("reverb", "Trap ad-libs on a send"), -10, -14, -60, { 0, 20, 0, -10, 10, 10 }, { true, true, true }, 4.24f);
            add ("Melodic rap", "Tuned and floating, smooth S, a dotted echo and a long plate behind the words.",
                 { st ("tune", "Melodic rap lead"), st ("rider", "Melodic rap lead"), st ("eq", "Melodic rap lead"), st ("deesser", "Melodic rap lead"),
                   st ("comp", "Melodic rap lead"), LookStage { "saturation", "Melodic rap lead", { { "os", 1.0f } } }, st ("limiter", "Vocal: stop") },
                 st ("delay", "Melodic rap lead on a send"), st ("reverb", "Melodic rap lead on a send"), -12, -12, -18, { 0, 0, 0, 0, 15, 10 }, { true, true, true }, 0.30f);
            add ("Drill", "Flat and cold, dark but clear, every bar at one height, a cold slap and a short dark room.",
                 { st ("tune", "Drill lead"), st ("rider", "Drill lead"), st ("eq", "Drill lead"), st ("deesser", "Drill lead"), st ("comp", "Drill lead"),
                   LookStage { "saturation", "Drill lead", { { "os", 1.0f } } }, st ("limiter", "Rap vocal bus") },
                 st ("delay", "Drill lead"), st ("reverb", "Drill lead"), -16, -18, -60, { 0, 25, -10, 0, -10, 0 }, { true, true, true }, 5.12f);
            add ("Boom bap", "Thick and forward, hardly tuned, even but still alive, a rap slapback and a dusty short room.",
                 { st ("tune", "Boom bap lead"), st ("rider", "Boom bap lead"), st ("eq", "Boom bap lead"), st ("deesser", "Boom bap lead"), st ("comp", "Boom bap lead"),
                   LookStage { "saturation", "Boom bap lead", { { "os", 1.0f } } }, st ("limiter", "Vocal: stop") },
                 st ("delay", "Boom bap lead"), st ("reverb", "Boom bap lead"), -16, -18, -60, { 0, 0, 0, 15, -10, 0 }, { true, true, true }, 1.83f);
            add ("R&B runs", "Warm body and silk on top, runs kept and notes landing, soft hands, a silk eighth and a silk plate.",
                 { st ("tune", "R&B lead"), st ("rider", "R&B lead"), st ("eq", "R&B lead"), st ("deesser", "R&B lead"), st ("comp", "R&B lead"), st ("limiter", "Vocal: stop") },
                 st ("delay", "R&B lead"), st ("reverb", "R&B lead"), -14, -12, -18, { 0, 0, 0, 10, 10, 0 }, { true, true, true }, 1.36f);
            add ("Clean pop", "Polished and close, clean low and a shiny top, every word in place, a quarter and an eighth and a shiny plate.",
                 { st ("tune", "Pop lead"), st ("rider", "Vocal: every word"), st ("eq", "Pop lead"), st ("deesser", "Pop lead"), st ("comp", "Pop lead"),
                   st ("imager", "Lead vocal"), st ("limiter", "Vocal: stop") },
                 st ("delay", "Pop lead"), st ("reverb", "Pop lead"), -16, -14, -60, { 10, 10, 10, 0, 0, 0 }, { true, true, true }, 2.19f);
            add ("Cloud", "Soft and far, a soft lock, phrases rather than words, long quarters and an endless wash.",
                 { st ("tune", "Cloud rap voice"), st ("rider", "Vocal: phrases"), st ("eq", "Cloud rap voice"), st ("deesser", "Vocal: smooth"),
                   st ("comp", "Melodic rap lead"), st ("limiter", "Vocal: stop") },
                 st ("delay", "Cloud rap voice"), st ("reverb", "Cloud rap voice"), -10, -8, -12, { 0, -10, -10, 0, 30, 15 }, { true, true, true }, -0.16f);
            add ("Afro", "Light and clear, a light lock, every word in place, a dotted bounce and a small bright hall.",
                 { st ("tune", "Afrobeats lead"), st ("rider", "Vocal: every word"), st ("eq", "Afrobeats lead"), st ("deesser", "Vocal: smooth"),
                   st ("comp", "Pop lead"), st ("imager", "Lead vocal"), st ("limiter", "Vocal: stop") },
                 st ("delay", "Afrobeats lead"), st ("reverb", "Afrobeats lead"), -14, -14, -60, { 0, 0, 10, 0, 0, 0 }, { true, true, true }, 1.10f);
            add ("Whisper", "Only breath and edge, left as it is, every word heard, the S gone and the breath kept, close air around the head.",
                 { st ("tune", "Whisper layer"), st ("rider", "Whisper layer"), st ("eq", "Whisper layer"), st ("deesser", "Whisper layer"),
                   st ("comp", "Whisper layer"), st ("imager", "Whisper layer"), st ("limiter", "Vocal: stop") },
                 st ("delay", "Whisper layer"), st ("reverb", "Whisper layer"), -18, -16, -60, { 0, 0, 0, 0, 0, 0 }, { true, true, true }, 1.04f);
            add ("Hook stack", "Doubles locked, one voice out of many, one S, choir width, wide quarters and a widener hall.",
                 { st ("tune", "Hook stack"), st ("rider", "Gospel hook stack"), st ("eq", "Gospel hook stack"), st ("deesser", "Gospel hook stack"),
                   st ("comp", "Gospel hook stack"), st ("imager", "Gospel hook stack"), st ("limiter", "Gospel hook stack") },
                 st ("delay", "Gospel hook stack"), st ("reverb", "Hook stack"), -14, -10, -18, { 0, 10, 0, 0, 10, 0 }, { true, true, true }, 1.59f);
            add ("As recorded", "Nothing added: your voice as it was recorded, to compare against.", {}, {}, {}, -60, -60, -60, { 0, 0, 0, 0, 0, 0 }, { false, false, false }, 0.0f);
            return v;
        }();
        return all;
    }
}
