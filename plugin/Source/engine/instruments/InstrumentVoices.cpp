#include "InstrumentVoices.h"

#include "PianoSampleMap.h"

#include <algorithm>
#include <cmath>

namespace humscribe::engine::instruments
{

namespace
{
    constexpr float kSilence = 1.0e-4f;

    /** 2^(cents/1200) for the small modulation depths used here (|cents| < 100): 3rd-order series, < 0.01 cent error. */
    inline double smallCentsRatio (double cents) noexcept
    {
        const double x = cents * (0.6931471805599453 / 1200.0);
        return 1.0 + x * (1.0 + x * (0.5 + x * (1.0 / 6.0)));
    }

    /** One-pole smoothing coefficient for an exponential approach with time constant `seconds`. */
    inline float approachK (double seconds, double fs) noexcept
    {
        return 1.0f - decayCoef (seconds, fs);
    }

    inline float random01 (Noise& n) noexcept { return 0.5f * (n.next() + 1.0f); }
}

void InstrumentSetup::prepare (double fs)
{
    sampleRate = fs;
    maxHarmonicHz = std::min (0.42 * fs, 18000.0);
    tables = &WavetableSet::get();
    attack1ms = (float) (1.0 / (0.001 * fs));

    // Violin body: weak below the G string, main air and wood resonances, the dip around 1.5 kHz,
    // the "bridge hill" near 2.7 kHz and the steep roll-off above ~7 kHz.
    violinBody[0] = BiquadCoefs::highPass (fs, 170.0, 0.7);
    violinBody[1] = BiquadCoefs::peak (fs, 285.0, 2.5, 5.0);
    violinBody[2] = BiquadCoefs::peak (fs, 480.0, 3.0, 4.0);
    violinBody[3] = BiquadCoefs::peak (fs, 1500.0, 1.5, -4.0);
    violinBody[4] = BiquadCoefs::peak (fs, 2700.0, 1.2, 6.0);
    violinBody[5] = BiquadCoefs::lowPass (fs, 7000.0, 0.7);
    violinBowNoise = BiquadCoefs::bandPass (fs, 3200.0, 0.8);

    // Guitar body: Helmholtz air mode and the first two top-plate modes.
    guitarBody[0] = BiquadCoefs::bandPass (fs, 100.0, 5.0);
    guitarBody[1] = BiquadCoefs::bandPass (fs, 205.0, 7.0);
    guitarBody[2] = BiquadCoefs::bandPass (fs, 400.0, 4.0);

    fluteAirHigh = BiquadCoefs::highPass (fs, 2500.0, 0.7);
    reedAirHigh = BiquadCoefs::highPass (fs, 4000.0, 0.7);
}

//==============================================================================
void SampledPianoVoice::start (const InstrumentSetup& s, const PianoSampleBank& bank, int pitch, float velocity) noexcept
{
    // The set has two layers split at MIDI velocity 80/81; crossfading 72..88 hides the timbre jump.
    const float v127 = velocity * 127.0f;
    const float hard = std::clamp ((v127 - 72.0f) / 16.0f, 0.0f, 1.0f);

    // The set's soft and hard samples are normalised to about the same level (measured: within
    // ~2 dB on most keys), so the layer only sets the timbre and loudness follows the same
    // velocity curve as the soft piano.
    const float curve = 0.2f + 0.8f * velocity;
    const float layerGain[2] = { curve, curve };
    const float layerWeight[2] = { 1.0f - hard, hard };

    numReaders = 0;
    for (int layer = 0; layer < 2; ++layer)
    {
        if (layerWeight[layer] <= 0.0f)
            continue;
        const auto& region = bank.regionFor (layer, pitch);
        if (region.data == nullptr || region.length <= 0)
            continue;
        auto& r = readers[numReaders++];
        r.region = &region;
        r.pos = 0.0;
        const double cents = (pitch - region.rootKey) * 100.0 + region.tuneCents;
        r.inc = std::pow (2.0, cents / 1200.0) * region.sampleRate / s.sampleRate;
        r.weight = layerWeight[layer] * layerGain[layer] * (1.0f / 32768.0f);
    }

    env = 0.0f;
    attacking = true;
    released = false;
    attackStep = s.attack1ms;   // 1 ms: keeps the hammer attack but guarantees a click-free start
    // Dampers stop the strings in a few tenths of a second; the top octave and a half has none.
    releaseCoef = decayCoef (pitch >= 89 ? 0.35 : 0.11, s.sampleRate);
}

bool SampledPianoVoice::render (float* out, int numSamples, float gain) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        if (attacking)
        {
            env += attackStep;
            if (env >= 1.0f) { env = 1.0f; attacking = false; }
        }
        if (released)
        {
            env *= releaseCoef;
            if (env < kSilence)
                return false;
        }

        float sum = 0.0f;
        for (int k = 0; k < numReaders; ++k)
        {
            auto& r = readers[k];
            const auto& reg = *r.region;
            const int ip = (int) r.pos;
            const float f = (float) (r.pos - ip);
            const int16_t* d = reg.data + ip;

            // 4-point, 3rd-order Hermite interpolation (guard samples make d[-1] .. d[2] always valid).
            const float xm1 = d[-1], x0 = d[0], x1 = d[1], x2 = d[2];
            const float c1 = 0.5f * (x1 - xm1);
            const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
            const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
            sum += r.weight * (((c3 * f + c2) * f + c1) * f + x0);

            r.pos += r.inc;
            if (reg.loopEnd > 0)
            {
                while (r.pos >= (double) reg.loopEnd)
                    r.pos -= (double) (reg.loopEnd - reg.loopStart);
            }
            else if (r.pos >= (double) reg.length)
            {
                readers[k] = readers[numReaders - 1];   // one-shot sample finished
                --numReaders;
                --k;
            }
        }

        out[i] += gain * env * sum;

        if (numReaders == 0)
            return false;
    }
    return true;
}

//==============================================================================
void GuitarVoice::tuneString (String& str, double fs, double hz, double t60, double brightHz, int maxLength) noexcept
{
    // Loop = delay line (N samples) + one-pole loss filter + first-order all-pass. The all-pass
    // supplies the fractional delay so the total phase delay at the fundamental is exactly fs / hz.
    const double w = kTwoPi * hz / fs;
    const double b = std::exp (-kTwoPi * std::clamp (brightHz, 50.0, 0.45 * fs) / fs);
    const double lossDelay = std::atan2 (b * std::sin (w), 1.0 - b * std::cos (w)) / w;
    const double remaining = fs / hz - lossDelay;
    int n = (int) std::floor (remaining - 0.5);
    n = std::clamp (n, 2, maxLength);
    const double frac = std::clamp (remaining - n, 0.0, 1.99);
    const double ap = std::sin ((1.0 - frac) * w * 0.5) / std::sin ((1.0 + frac) * w * 0.5);

    // Loop gain at the fundamental sets its T60; higher partials decay faster through the low-pass.
    const double mag = (1.0 - b) / std::sqrt (1.0 - 2.0 * b * std::cos (w) + b * b);
    auto gainFor = [&] (double seconds)
    {
        const double perPeriod = std::pow (10.0, -3.0 / (hz * std::max (0.01, seconds)));
        return std::min (0.99995, perPeriod / mag);
    };

    str.length = n;
    str.index = 0;
    str.omega = w;
    str.lossB = (float) b;
    str.lossG = (float) (gainFor (t60) * (1.0 - b));
    str.releaseG = (float) (gainFor (0.15) * (1.0 - b));
    str.lossState = 0.0f;
    str.apCoef = (float) std::clamp (ap, -0.99, 0.99);
    str.apX1 = str.apY1 = 0.0f;
}

void GuitarVoice::start (const InstrumentSetup& s, float* memoryA, float* memoryB, int maxLength,
                         double hz, float velocity, Noise& noise) noexcept
{
    const double fs = s.sampleRate;
    hz = std::min (hz, fs * 0.2);                       // the loop needs a few samples per period
    const double minHz = fs / (double) std::max (8, maxLength - 4);
    while (hz < minHz)
        hz *= 2.0;                                      // below the delay memory: play an octave up

    // Nylon string: long sustain in the bass, shorter in the treble.
    const double t60 = std::clamp (4.5 * std::pow (110.0 / hz, 0.55), 0.6, 7.0);
    // Loop low-pass corner: high enough that upper partials ring for a while (they still die
    // faster than the fundamental). High notes pass the filter more often per second, so their
    // corner is raised to keep some brightness.
    const double bright = (6000.0 + 8000.0 * velocity) * std::sqrt (std::max (1.0, hz / 220.0));

    strings[0].line = memoryA;
    strings[1].line = memoryB;
    tuneString (strings[0], fs, hz, t60, bright, maxLength);
    // Second polarisation: slightly sharp, longer and darker; its slow beating with the first
    // gives the "alive" quality of a real string.
    tuneString (strings[1], fs, hz * centsToRatio (0.9), t60 * 1.35, bright * 0.8, maxLength);

    // Excitation = the string's shape when released: a triangle peaked at the plucking point
    // (~1/7 .. 1/5 along the string, which also gives the pick-position comb notches), plus a
    // little noise for the finger/nail contact. Strong low partials: a mellow nylon pluck.
    // Soft plucks are darker (low-passed shape), DC removed, normalised.
    auto& a = strings[0];
    const int apex = std::clamp ((int) std::lround ((0.14 + 0.06 * random01 (noise)) * a.length), 1, a.length - 1);
    const float k = 0.25f + 0.65f * velocity;
    float lp = 0.0f;
    for (int n = 0; n < a.length; ++n)
    {
        const float shape = n < apex ? (float) n / (float) apex
                                     : (float) (a.length - n) / (float) (a.length - apex);
        lp += k * (shape + 0.12f * noise.next() - lp);
        a.line[n] = lp;
    }

    double mean = 0.0;
    for (int n = 0; n < a.length; ++n)
        mean += a.line[n];
    mean /= a.length;
    double energy = 0.0;
    for (int n = 0; n < a.length; ++n)
    {
        a.line[n] -= (float) mean;
        energy += (double) a.line[n] * a.line[n];
    }
    const float norm = (float) (0.5 / std::sqrt (std::max (1.0e-12, energy / a.length)));
    for (int n = 0; n < a.length; ++n)
        a.line[n] *= norm;

    auto& b = strings[1];
    for (int n = 0; n < b.length; ++n)
        b.line[n] = a.line[std::min (n, a.length - 1)];

    // Start reading the loop where the shape crosses zero, so the first output sample is ~0
    // (the 1 ms ramp then only has to smooth the slope, not a step).
    int start = 0;
    float smallest = 1.0e9f;
    for (int n = 0; n < a.length; ++n)
        if (std::abs (a.line[n]) < smallest)
        {
            smallest = std::abs (a.line[n]);
            start = n;
        }
    a.index = start;
    b.index = std::min (start, b.length - 1);

    for (auto& f : body)
        f = Biquad {};
    mixB = 0.35f;
    env = 1.0f;
    attack = 0.0f;
    follower = 0.25f;
    followerK = onePoleK (15.0, fs);
    releaseCoef = decayCoef (0.07, fs);
    released = false;
}

void GuitarVoice::release() noexcept
{
    // Fingers damp the string: the loop loses energy fast, and the envelope makes sure it ends.
    released = true;
    for (auto& str : strings)
        str.lossG = str.releaseG;
}

bool GuitarVoice::render (const InstrumentSetup& s, float* out, int numSamples, float gain) noexcept
{
    for (int i = 0; i < numSamples; ++i)
    {
        if (attack < 1.0f)
            attack = std::min (1.0f, attack + s.attack1ms);
        if (released)
        {
            env *= releaseCoef;
            if (env < kSilence)
                return false;
        }

        float y = 0.0f;
        for (int k = 0; k < 2; ++k)
        {
            auto& str = strings[k];
            const float x = str.line[str.index];
            const float lpOut = str.lossG * x + str.lossB * str.lossState;
            str.lossState = lpOut;
            const float apOut = str.apCoef * lpOut + str.apX1 - str.apCoef * str.apY1;
            str.apX1 = lpOut;
            str.apY1 = apOut;
            str.line[str.index] = apOut;
            if (++str.index >= str.length)
                str.index = 0;
            y += (k == 0 ? 1.0f : mixB) * x;
        }

        const float withBody = y + 1.1f * body[0].process (s.guitarBody[0], y)
                                 + 0.7f * body[1].process (s.guitarBody[1], y)
                                 + 0.4f * body[2].process (s.guitarBody[2], y);

        follower += followerK * (std::abs (y) - follower);
        out[i] += gain * env * attack * withBody;

        if (follower < 2.0e-5f)
            return false;   // natural decay finished
    }
    return true;
}

//==============================================================================
void Vibrato::setup (double fs, double rateHz, double delaySeconds, double fadeSeconds, float cents) noexcept
{
    phase = 0.0;
    inc = kTwoPi * rateHz / fs;
    delay = (int) (delaySeconds * fs);
    fade = 0.0f;
    fadeStep = (float) (1.0 / (std::max (0.01, fadeSeconds) * fs));
    depthCents = cents;
}

float Vibrato::next() noexcept
{
    if (delay > 0)
    {
        --delay;
        return 0.0f;
    }
    fade = std::min (1.0f, fade + fadeStep);
    const float v = (float) std::sin (phase) * fade;
    phase += inc;
    if (phase >= kTwoPi)
        phase -= kTwoPi;
    return v;
}

//==============================================================================
void ViolinVoice::start (const InstrumentSetup& s, double hz, float velocity, Noise& noise) noexcept
{
    const double fs = s.sampleRate;
    hz = std::min (hz, fs * 0.45);
    baseInc = hz / fs;
    phase = random01 (noise);
    level = s.tables->bowed.levelFor (hz, s.maxHarmonicHz, centsToRatio (40.0));

    vibrato.setup (fs, 5.3 + 0.5 * random01 (noise), 0.28, 0.40, 16.0f);
    jitter = jitterTarget = 0.0f;
    jitterCountdown = 0;

    amp = 0.0f;
    ampTarget = 1.0f;                                   // velocity scales the voice gain
    attackK = approachK (0.10 - 0.05 * velocity, fs);     // bow takes the string in 50..150 ms
    releaseCoef = decayCoef (0.10, fs);

    // Brightness opens during the attack as the Helmholtz motion establishes itself.
    bright = onePoleK (hz * 2.0, fs);
    brightTarget = onePoleK (std::min (0.45 * fs, 2500.0 + 7000.0 * velocity), fs);
    brightK = approachK (0.12, fs);
    lp1 = lp2 = 0.0f;
    bowNoise = 1.0f;

    for (auto& f : body)
        f = Biquad {};
    noiseFilter = Biquad {};
    released = false;
}

bool ViolinVoice::render (const InstrumentSetup& s, float* out, int numSamples, float gain, Noise& noise) noexcept
{
    const auto& table = s.tables->bowed;
    const float noiseSettle = approachK (0.12, s.sampleRate);

    for (int i = 0; i < numSamples; ++i)
    {
        if (released)
        {
            amp *= releaseCoef;
            if (amp < kSilence)
                return false;
        }
        else
        {
            amp += attackK * (ampTarget - amp);
        }

        // Slow random pitch wander (bow and finger), a few cents.
        if (--jitterCountdown <= 0)
        {
            jitterTarget = 2.5f * noise.next();
            jitterCountdown = 1024;
        }
        jitter += 0.0005f * (jitterTarget - jitter);

        const double cents = vibrato.next() * vibrato.depthCents + jitter;
        const float x = table.read (level, phase);
        phase += baseInc * smallCentsRatio (cents);
        if (phase >= 1.0)
            phase -= 1.0;

        bright += brightK * (brightTarget - bright);
        lp1 += bright * (x - lp1);
        lp2 += bright * (lp1 - lp2);

        bowNoise += noiseSettle * (0.3f - bowNoise);
        float y = lp2 + 0.05f * bowNoise * noiseFilter.process (s.violinBowNoise, noise.next());

        for (int k = 0; k < 6; ++k)
            y = body[k].process (s.violinBody[k], y);

        out[i] += gain * amp * y;
    }
    return true;
}

//==============================================================================
void FluteVoice::start (const InstrumentSetup& s, double hz, float velocity) noexcept
{
    const double fs = s.sampleRate;
    hz = std::min (hz, fs * 0.45);
    baseInc = hz / fs;
    phase = 0.0;
    level = s.tables->flute.levelFor (hz, s.maxHarmonicHz, centsToRatio (40.0));

    vibrato.setup (fs, 5.0, 0.35, 0.5, 9.0f);
    scoop = -12.0f;                                  // starts slightly flat and settles (breath attack)
    scoopCoef = decayCoef (0.03, fs);

    amp = 0.0f;
    attackK = approachK (0.065 - 0.025 * velocity, fs);
    releaseCoef = decayCoef (0.07, fs);
    chiff = 1.0f;
    chiffCoef = decayCoef (0.035, fs);

    // Tonal breath noise: noise through a band-pass at the fundamental (the bore's resonance),
    // normalised by its bandwidth so the amount does not depend on pitch. Softer playing is breathier.
    const double q = 3.0;
    breathBand = BiquadCoefs::bandPass (fs, hz, q);
    const double bandwidth = std::max (10.0, std::min (hz, 0.45 * fs) / q);
    breath = (float) ((0.11 - 0.05 * velocity) * std::sqrt (0.5 * fs / bandwidth) * 0.55);
    toneK = onePoleK (std::min (0.45 * fs, hz * (3.0 + 4.0 * velocity)), fs);
    tone = 0.0f;
    breathFilter = Biquad {};
    airFilter = Biquad {};
    released = false;
}

bool FluteVoice::render (const InstrumentSetup& s, float* out, int numSamples, float gain, Noise& noise) noexcept
{
    const auto& table = s.tables->flute;

    for (int i = 0; i < numSamples; ++i)
    {
        if (released)
        {
            amp *= releaseCoef;
            if (amp < kSilence)
                return false;
        }
        else
        {
            amp += attackK * (1.0f - amp);
        }

        const float lfo = vibrato.next();
        scoop *= scoopCoef;
        const float x = table.read (level, phase);
        phase += baseInc * smallCentsRatio (lfo * vibrato.depthCents + scoop);
        if (phase >= 1.0)
            phase -= 1.0;

        tone += toneK * (x - tone);
        chiff *= chiffCoef;

        const float n = noise.next();
        const float air = airFilter.process (s.fluteAirHigh, n);
        const float y = tone
                      + breath * breathFilter.process (breathBand, n)
                      + (0.045f + 0.25f * chiff) * air;

        // Flute vibrato is largely a breath-pressure (amplitude) modulation.
        out[i] += gain * amp * (1.0f + 0.10f * lfo) * y;
    }
    return true;
}

//==============================================================================
void HarmoniumVoice::start (const InstrumentSetup& s, double hz, float velocity, Noise& noise) noexcept
{
    const double fs = s.sampleRate;
    hz = std::min (hz, fs * 0.45);
    // Reed pair tuned +-3 cents apart: a slow, gentle beating ("celeste").
    incA = hz * centsToRatio (3.0) / fs;
    incB = hz * centsToRatio (-3.0) / fs;
    phaseA = 0.0;
    phaseB = random01 (noise);
    level = s.tables->reed.levelFor (hz, s.maxHarmonicHz, centsToRatio (4.0));

    wobblePhase = 0.0;
    wobbleInc = kTwoPi * (0.8 + 0.3 * random01 (noise)) / fs;
    amp = 0.0f;
    attackK = approachK (0.045, fs);
    releaseCoef = decayCoef (0.06, fs);

    // Bellows swell: the pressure (and with it loudness and brightness) keeps rising for ~1 s.
    swell = 0.7f;
    swellK = approachK (0.35, fs);
    lpMinK = onePoleK (std::max (1200.0, hz * 3.0), fs);
    lpMaxK = onePoleK (std::min (0.45 * fs, 4500.0 + 3500.0 * velocity), fs);
    lp = 0.0f;
    air = 0.012f;
    airFilter = Biquad {};
    released = false;
}

bool HarmoniumVoice::render (const InstrumentSetup& s, float* out, int numSamples, float gain, Noise& noise) noexcept
{
    const auto& table = s.tables->reed;

    for (int i = 0; i < numSamples; ++i)
    {
        if (released)
        {
            amp *= releaseCoef;
            if (amp < kSilence)
                return false;
        }
        else
        {
            amp += attackK * (1.0f - amp);
        }

        swell += swellK * (1.0f - swell);
        const float wobble = 1.0f + 0.03f * (float) std::sin (wobblePhase);
        wobblePhase += wobbleInc;
        if (wobblePhase >= kTwoPi)
            wobblePhase -= kTwoPi;

        const float x = 0.5f * (table.read (level, phaseA) + table.read (level, phaseB));
        phaseA += incA;
        if (phaseA >= 1.0) phaseA -= 1.0;
        phaseB += incB;
        if (phaseB >= 1.0) phaseB -= 1.0;

        const float pressure = std::clamp ((swell - 0.7f) / 0.3f, 0.0f, 1.0f);
        lp += (lpMinK + (lpMaxK - lpMinK) * pressure) * (x - lp);

        const float y = lp + air * airFilter.process (s.reedAirHigh, noise.next());
        out[i] += gain * amp * swell * wobble * y;
    }
    return true;
}

} // namespace humscribe::engine::instruments
