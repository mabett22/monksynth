#include "synth_internal.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static float l[8192], r[8192], ref_l[8192], ref_r[8192];

static MonkSynthEngine *engine(float sr, int voices, float sensitivity) {
    MonkSynthEngine *s = monk_synth_new(sr);
    assert(s && s->strike_sensitivity == 0 && s->strike_gain == 1);
    monk_synth_set_unison(s, voices);
    monk_synth_set_delay_mix(s, 0);
    monk_synth_set_strike_sensitivity(s, sensitivity);
    return s;
}

static void render(MonkSynthEngine *s, unsigned n) {
    assert(n <= 8192);
    monk_synth_process(s, l, r, n);
    for (unsigned i = 0; i < n; ++i)
        assert(isfinite(l[i]) && isfinite(r[i]));
}

static void curve(void) {
    MonkSynthEngine *s = engine(48000, 1, 0);
    for (int level = 0; level <= 4; ++level) {
        float sensitivity = level / 4.0f;
        monk_synth_set_strike_sensitivity(s, sensitivity);
        float last = -1;
        for (int i = 0; i <= 127; ++i) {
            float v = i / 127.0f;
            monk_synth_note_on(s, 60, v);
            render(s, 256);
            assert(s->strike_gain == 1.0f - sensitivity * (1.0f - v));
            assert(level ? s->strike_gain > last : s->strike_gain == 1);
            last = s->strike_gain;
        }
    }
    const float bad[] = {NAN, INFINITY, -INFINITY, -7, 3};
    for (int i = 0; i < 5; ++i) {
        monk_synth_set_strike_sensitivity(s, bad[i]);
        assert(s->strike_sensitivity == (i == 4 ? 1 : 0));
        monk_synth_set_strike_sensitivity(s, 1);
        monk_synth_note_on(s, 60, bad[i]);
        render(s, 256);
        assert(s->strike_gain == (i == 3 ? 0 : 1));
        assert(s->held[0].velocity == s->strike_gain);
    }
    monk_synth_free(s);
    puts("PASS curve: 5 x 128 velocities, monotonic, unity, clamp, NaN and infinities");
}

static void stack(void) {
    MonkSynthEngine *s = engine(48000, 1, 1);
    monk_synth_note_on(s, 60, .125f);
    render(s, 1);
    assert(s->strike_gain == .125f);
    render(s, 511);
    monk_synth_note_on(s, 67, 1);
    render(s, 1);
    assert(s->strike_gain > .125f && s->strike_gain < .13f);
    render(s, 256);
    assert(s->strike_gain == 1);
    monk_synth_note_off(s, 67);
    render(s, 256);
    assert(s->strike_gain == .125f);
    monk_synth_note_on(s, 62, 1);
    monk_synth_note_on(s, 63, .25f);
    monk_synth_note_off(s, 60);
    render(s, 256);
    assert(s->strike_gain == .25f);
    monk_synth_note_on(s, 63, .5f);
    assert(s->held_count == 2 && s->strike_velocity == .5f);
    monk_synth_note_off(s, 63);
    render(s, 256);
    assert(s->strike_gain == 1);
    monk_synth_note_on(s, 62, .25f);
    render(s, 256);
    monk_synth_set_pitch_hz(s, 220);
    render(s, 256);
    assert(s->strike_gain == 1 && s->held[0].velocity == .25f);
    monk_synth_restore_note_stack(s);
    render(s, 256);
    assert(s->strike_gain == .25f);
    monk_synth_note_off(s, 62);
    render(s, 1);
    assert(s->strike_gain == .25f && !s->held_count);
    monk_synth_note_on(s, 60, 1);
    render(s, 1);
    assert(s->strike_gain > .25f && s->strike_gain < .255f);
    monk_synth_note_off(s, 60);
    render(s, 2048);
    monk_synth_note_on(s, 61, .25f);
    render(s, 1);
    assert(s->strike_gain == .25f);
    monk_synth_reset(s);
    assert(!s->held_count && s->strike_sensitivity == 1 && s->strike_gain == 1);
    monk_synth_set_pitch_hz(s, 220);
    render(s, 512);
    assert(s->strike_gain == 1 && !s->held_count);
    monk_synth_reset(s);
    for (int i = 0; i < MONK_MAX_NOTES; ++i)
        monk_synth_note_on(s, (uint8_t)(40 + i), .5f);
    monk_synth_note_on(s, 80, .75f);
    render(s, 512);
    assert(s->held_count == MONK_MAX_NOTES && s->strike_gain == .75f);
    assert(fabsf(s->last_base_hz - monk_midi_note_to_freq(80)) < .001f);
    monk_synth_note_off(s, 80);
    render(s, 512);
    assert(s->strike_gain == .5f && s->held_count == MONK_MAX_NOTES);
    monk_synth_reset(s);
    monk_synth_note_on(s, 60, 1);
    monk_synth_note_on(s, 61, .125f); /* same sample, no audio between events */
    render(s, 1);
    assert(s->strike_gain == .125f);
    monk_synth_set_release(s, .2f);
    monk_synth_note_off(s, 61);
    monk_synth_note_off(s, 60);
    monk_synth_reset(s);
    monk_synth_note_on(s, 60, .25f);
    render(s, 1);
    assert(s->strike_gain == .25f);
    monk_synth_free(s);
    puts("PASS simultaneous note priority and first sample after reset during release");
    puts("PASS priority, fallback, repeats, XY, residual overlap, reset, capacity");
}

static void audio(float sr, int voices) {
    MonkSynthEngine *a = engine(sr, voices, 0), *b = engine(sr, voices, 1);
    monk_synth_set_release(a, .2f);
    monk_synth_set_release(b, .2f);
    monk_synth_note_on(a, 60, 1);
    monk_synth_note_on(b, 60, .25f);
    for (int pass = 0; pass < 4; ++pass) {
        if (pass == 1 || pass == 2) {
            int count = pass == 1 ? 10 : 1;
            monk_synth_set_unison(a, count);
            monk_synth_set_unison(b, count);
        }
        if (pass == 3) {
            monk_synth_note_off(a, 60);
            monk_synth_note_off(b, 60);
        }
        monk_synth_process(a, ref_l, ref_r, 2048);
        render(b, 2048);
        double energy = 0;
        for (int i = 0; i < 2048; ++i) {
            assert(l[i] == ref_l[i] * .25f && r[i] == ref_r[i] * .25f);
            energy += l[i] * l[i];
        }
        assert(energy > 1e-8 && a->current_out_gain == b->current_out_gain);
        assert(a->voices[0].env_level == b->voices[0].env_level);
    }
    monk_synth_free(a);
    monk_synth_free(b);
}

static void smoothing(float sr) {
    MonkSynthEngine *a = engine(sr, 1, 0), *b = engine(sr, 1, 0);
    monk_synth_note_on(a, 60, 0);
    monk_synth_note_on(b, 60, 0);
    render(a, 1024);
    render(b, 1024);
    for (int pass = 0; pass < 2; ++pass) {
        const float target = pass ? 1.0f : 0.0f;
        monk_synth_set_strike_sensitivity(a, 1 - target);
        monk_synth_set_strike_sensitivity(b, 1 - target);
        monk_synth_process(a, ref_l, ref_r, 2048);
        int frames = 0;
        for (int i = 0; i < 2048; ++i) {
            const float prev = b->strike_gain;
            monk_synth_process(b, l + i, r + i, 1);
            assert(fabsf(b->strike_gain - prev) <= 1.0f / (.005f * sr) + 1e-7f);
            assert(b->strike_gain >= 0 && b->strike_gain <= 1);
            if (prev != target)
                ++frames;
        }
        assert(fabsf(frames - .005f * sr) <= 1.1f);
        assert(b->strike_gain == target && a->strike_gain == target);
        assert(memcmp(l, ref_l, 2048 * sizeof(float)) == 0);
        assert(memcmp(r, ref_r, 2048 * sizeof(float)) == 0);
        printf("PASS %.0f Hz, slew to %.0f in %d samples, 2048 vs 1 bit-identical\n", sr, target,
               frames);
    }
    monk_synth_set_sample_rate(b, 96000);
    monk_synth_set_strike_sensitivity(b, 1);
    render(b, 240);
    assert(fabsf(b->strike_gain - .5f) < 1e-4f);
    monk_synth_free(a);
    monk_synth_free(b);
}

/* Seed a common echo. Copy the actual delay state as a tap-only reference
 * and check dry + taps before the new input can return. */
static void echoes(void) {
    MonkSynthEngine *a = engine(48000, 1, 0), *b = engine(48000, 1, 0);
    monk_synth_set_delay_mix(a, 1);
    monk_synth_note_on(a, 60, .25f);
    monk_synth_note_on(b, 60, .25f);
    render(a, 4096);
    render(b, 4096);
    monk_synth_note_off(a, 60);
    monk_synth_note_off(b, 60);
    render(a, 8192);
    render(b, 8192);
    render(a, 3072);
    render(b, 3072);
    MonkSynthEngine *taps = engine(48000, 1, 0);
    taps->delay = a->delay;
    static float zero[8192];
    monk_delay_process(&taps->delay, zero, ref_l, ref_r, 8192);
    monk_synth_set_strike_sensitivity(a, 1);
    monk_synth_set_strike_sensitivity(b, 1);
    monk_synth_note_on(a, 60, .125f);
    monk_synth_note_on(b, 60, .125f);
    render(a, 8192);
    render(b, 8192);
    double el = 0, er = 0, dry = 0;
    for (int i = 0; i < 8192; ++i) {
        assert(a->scratch_l[i] == b->scratch_mono[i] + ref_l[i]);
        assert(a->scratch_r[i] == b->scratch_mono[i] + ref_r[i]);
        assert(a->current_out_gain == b->current_out_gain);
        el += ref_l[i] * ref_l[i];
        er += ref_r[i] * ref_r[i];
        dry += b->scratch_mono[i] * b->scratch_mono[i];
    }
    assert(el > 0 && er > 0 && dry > 0);
    printf("PASS new dry + unchanged taps, energies L=%g R=%g dry=%g\n", el, er, dry);
    monk_synth_free(taps);
    monk_synth_free(a);
    monk_synth_free(b);
}

int main(void) {
    int executed = 0;
    assert(++executed);
    if (!executed)
        return 1;
    curve();
    stack();
    const float rates[] = {44100, 48000, 96000, 192000};
    const int voices[] = {1, 3, 10};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 3; ++j)
            audio(rates[i], voices[j]);
        smoothing(rates[i]);
    }
    puts("PASS 4 rates x 3 counts: exact 0.25 amplitude through live unison and ADSR release");
    echoes();
    return 0;
}
