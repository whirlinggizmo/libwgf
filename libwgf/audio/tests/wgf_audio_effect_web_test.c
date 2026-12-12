#include <emscripten.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wgf_app.h"
#include "wgf_bus.h"
#include "wgf_effect.h"
#include "wgf_fs.h"
#include "wgf_resource.h"
#include "wgf_sound.h"
#include "wgf_time.h"
#include "wgf_voice.h"

/* Effects in a browser (tools/run_in_browser.py, which allows a page to play sound without an
 * input), played by Web Audio: what reaches the master gain read by an AnalyserNode the test
 * adds after it. A constant is heard as it is through a bus with an effect disabled (at equal
 * power, as a mono sound at pan 0 is), at its bus's volume, taken away by a high pass, let through
 * by a low pass; each bus has its nodes and
 * its effects between them; a delay's and a reverb's nodes are made (the reverb's AudioWorklet
 * once its module has loaded); and an effect destroyed leaves its bus's chain. */

static int failures, frames, stage;
static wgf_handle_t task, sound, voice;
static wgf_effect_t filter, delay, reverb;
static double due, base; /* the level as it is: a mono sound at pan 0, at equal power (-3 dB) */
static unsigned char wav[44 + 44100 * 2];

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

/* A second of a constant sample, 16-bit mono at 44.1 kHz. */
static int make_constant(unsigned char *out)
{
    const int count = 44100, data = count * 2;
    memcpy(out, "RIFF", 4);
    *(unsigned *)(out + 4) = (unsigned)(36 + data);
    memcpy(out + 8, "WAVEfmt ", 8);
    *(unsigned *)(out + 16) = 16;
    *(unsigned short *)(out + 20) = 1;
    *(unsigned short *)(out + 22) = 1;
    *(unsigned *)(out + 24) = 44100;
    *(unsigned *)(out + 28) = 44100 * 2;
    *(unsigned short *)(out + 32) = 2;
    *(unsigned short *)(out + 34) = 16;
    memcpy(out + 36, "data", 4);
    *(unsigned *)(out + 40) = (unsigned)data;
    for (int i = 0; i < count; i++) *(short *)(out + 44 + i * 2) = 16384; /* 0.5 */
    return 44 + data;
}

/* The mean of what reaches the master gain now. */
EM_JS(double, level, (void), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.master) return -1;
    if (!audio.testAnalyser) {
        audio.testAnalyser = audio.context.createAnalyser();
        audio.testAnalyser.fftSize = 2048;
        audio.master.connect(audio.testAnalyser);
    }
    var samples = new Float32Array(audio.testAnalyser.fftSize);
    audio.testAnalyser.getFloatTimeDomainData(samples);
    var sum = 0;
    for (var i = 0; i < samples.length; i++) sum += samples[i];
    return sum / samples.length;
})

/* How many effects are between a bus's two nodes; -1 for a bus without nodes. */
EM_JS(int, chain_length, (int bus), {
    var audio = Module.wgf_audio;
    var b = audio && audio.buses && audio.buses.get(bus);
    return b ? b.chain.length : -1;
})

EM_JS(int, reverb_loaded, (int effect), {
    var audio = Module.wgf_audio;
    var e = audio && audio.effects && audio.effects.get(effect);
    return e && e.node ? 1 : 0;
})

static bool near(double a, double b)
{
    const bool ok = fabs(a - b) < 0.02;
    if (!ok) printf("  level %.4f, expected %.4f\n", a, b);
    return ok;
}

/* Each stage once its wait has passed: what it checks of the one before, then its change. */
static double step(int at)
{
    const wgf_bus_t effects = wgf_bus_get_effects();
    switch (at) {
    case 0:
        level(); /* its analyser made, to have heard something by the next step */
        voice = wgf_voice_create(sound);
        wgf_voice_set_loop(voice, true);
        wgf_voice_play(voice);
        filter = wgf_effect_create_filter(effects, WGF_FILTER_HIGH_PASS);
        wgf_effect_set_enabled(filter, false);
        return 0.5;
    case 1:
        base = level();
        expect(base > 0.3 && base < 0.55, "heard through its bus, with a disabled effect, as it is");
        expect(chain_length((int)effects) == 0 && chain_length((int)wgf_bus_get_master()) == 0,
               "each bus has its nodes; a disabled effect isn't between them");
        wgf_bus_set_volume(effects, 0.5f);
        return 0.3;
    case 2:
        expect(near(level(), base * 0.5), "the bus's volume, in its output node");
        wgf_bus_set_volume(effects, 1.0f);
        wgf_effect_set_enabled(filter, true);
        return 0.5;
    case 3:
        expect(chain_length((int)effects) == 1 && fabs(level()) < 0.02, "a high pass takes a constant away");
        wgf_effect_set_filter_kind(filter, WGF_FILTER_LOW_PASS);
        return 0.5;
    case 4:
        expect(near(level(), base), "a low pass lets it through");
        delay = wgf_effect_create_delay(effects);
        reverb = wgf_effect_create_reverb(effects);
        wgf_effect_set_mix(delay, 0.0f);
        wgf_effect_set_mix(reverb, 0.0f);
        return 1.0;
    case 5:
        expect(chain_length((int)effects) == 3 && near(level(), base),
               "a delay and a reverb added, each at a mix of 0: as it is");
        expect(reverb_loaded((int)reverb), "the reverb's worklet loaded");
        wgf_effect_destroy(filter);
        wgf_effect_destroy(delay);
        return 0.3;
    case 6:
        expect(chain_length((int)effects) == 1, "destroyed effects leave the chain");
        wgf_effect_destroy(reverb);
        wgf_voice_destroy(voice);
        return -1.0;
    default:
        return -1.0;
    }
}

static int next;

static void on_frame(void *user)
{
    (void)user;
    if (++frames > 60 * 60) {
        printf("FAIL: still waiting at stage %d, step %d\n", stage, next);
        emscripten_force_exit(1);
        return;
    }
    if (stage == 0) {
        task = wgf_fs_write("sounds/constant.wav", wav, make_constant(wav));
        stage++;
    } else if (stage == 1 && wgf_fs_task_get_status(task) != WGF_FS_TASK_STATUS_PENDING) {
        expect(wgf_fs_task_get_status(task) == WGF_FS_TASK_STATUS_DONE, "the WAV written");
        wgf_fs_task_destroy(task);
        sound = wgf_sound_create("sounds/constant.wav");
        stage++;
    } else if (stage == 2 && wgf_resource_get_status(sound) != WGF_RESOURCE_STATUS_PENDING) {
        due = wgf_time_get_seconds();
        stage++;
    } else if (stage == 3 && wgf_time_get_seconds() >= due) {
        const double wait = step(next++);
        if (wait < 0.0) {
            if (failures == 0) printf("wgf_audio_effect_web_test: PASS\n");
            emscripten_force_exit(failures == 0 ? 0 : 1);
            return;
        }
        due = wgf_time_get_seconds() + wait;
    }
}

int main(void)
{
    wgf_app_run(NULL, NULL, on_frame, NULL, NULL);
    return 0;
}
