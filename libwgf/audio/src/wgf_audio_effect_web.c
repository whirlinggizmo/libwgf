/* Buses and effects on the web (wgf_bus.h, wgf_effect.h): each bus an input GainNode and an
 * output GainNode (its volume, 0 muted) into its parent's input, the master's into the master
 * GainNode (wgf_audio_voice_web.c); a voice's panner into its bus's input; a bus's effects
 * between its two nodes, in order. Each kind is the native mixer's arithmetic
 * (wgf_audio_dsp_priv.h): a filter a BiquadFilterNode (its Q in decibels for a low or high pass,
 * as the Web Audio API states it), a delay a DelayNode in a loop through a GainNode, and the
 * reverb Freeverb in an AudioWorklet, line for line wgf_audio_dsp.c's; until the worklet's module
 * has loaded, or where a page can't load one, a reverb lets the sound through as it is. Every
 * bus is carried into its nodes after any change to one (a fade's step among them), and a bus's
 * effects after any change to its chain. All of it once the first effect is made (the effect
 * hooks, wgf_audio_priv.h): until then a voice's panner goes into the master gain, its bus's
 * volume in its own gain, as before effects. The platform's half of effects. */
#include <emscripten.h>

#include "wgf_audio_priv.h"
#include "wgf_bus.h"
#include "wgf_effect.h"

EM_JS(void, wgf_audio_js_buses_begin, (void), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.context) return;
    audio.buses = audio.buses || new Map();
    audio.busesSeen = new Set();
})

/* A bus carried into its nodes; made where it is new. */
EM_JS(void, wgf_audio_js_bus, (int handle, int parent, double gain), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.context) return;
    var b = audio.buses.get(handle);
    if (!b) {
        b = {input: audio.context.createGain(), output: audio.context.createGain(), parent: -1, chain: []};
        b.input.connect(b.output);
        audio.buses.set(handle, b);
    }
    b.output.gain.value = gain;
    b.wantParent = parent;
    audio.busesSeen.add(handle);
})

/* Each bus's output into its parent's input (the master's into the master gain); a bus not
 * carried in this time is gone, its nodes let go of. */
EM_JS(void, wgf_audio_js_buses_end, (void), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.context) return;
    audio.buses.forEach(function(b, handle) {
        if (!audio.busesSeen.has(handle)) {
            b.input.disconnect();
            b.output.disconnect();
            audio.buses.delete(handle);
        }
    });
    audio.buses.forEach(function(b) {
        if (b.parent === b.wantParent) return;
        b.output.disconnect();
        var up = audio.buses.get(b.wantParent);
        b.output.connect(up ? up.input : audio.master);
        b.parent = b.wantParent;
    });
})

/* The reverb's processor: Freeverb, as wgf_audio_dsp.c runs it. Its module is loaded once a
 * context, from a blob; `ready` once it has. */
EM_JS(void, wgf_audio_js_reverb_load, (void), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.context || audio.reverbLoading) return;
    audio.reverbLoading = true;
    if (!audio.context.audioWorklet) return; /* not a secure page: a reverb lets the sound through */
    var source = `
class WgfReverb extends AudioWorkletProcessor {
    static get parameterDescriptors() {
        return [{name: 'room', defaultValue: 0.5}, {name: 'damping', defaultValue: 0.5},
                {name: 'mix', defaultValue: 0.3}];
    }
    constructor() {
        super();
        var combs = [1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617], allpasses = [556, 441, 341, 225];
        var scaled = function(length) { return Math.max(1, Math.floor(length * sampleRate / 44100 + 0.5)); };
        this.combs = [0, 1].map(function(c) {
            return combs.map(function(l) { return {buffer: new Float32Array(scaled(l + c * 23)), at: 0, store: 0}; });
        });
        this.allpasses = [0, 1].map(function(c) {
            return allpasses.map(function(l) { return {buffer: new Float32Array(scaled(l + c * 23)), at: 0}; });
        });
    }
    process(inputs, outputs, parameters) {
        var input = inputs[0], output = outputs[0];
        var feedback = parameters.room[0] * 0.28 + 0.7, damp = parameters.damping[0] * 0.4, mix = parameters.mix[0];
        var frames = output[0].length;
        for (var i = 0; i < frames; i++) {
            var left = input.length > 0 ? input[0][i] : 0;
            var right = input.length > 1 ? input[1][i] : left;
            var into = Math.fround((left + right) * 0.015);
            for (var c = 0; c < output.length && c < 2; c++) {
                var out = 0;
                var lines = this.combs[c];
                for (var k = 0; k < lines.length; k++) {
                    var line = lines[k], held = line.buffer[line.at];
                    line.store = Math.fround(held * (1 - damp) + line.store * damp);
                    if (Math.abs(line.store) < 1e-20) line.store = 0;
                    line.buffer[line.at] = into + line.store * feedback;
                    if (++line.at === line.buffer.length) line.at = 0;
                    out += held;
                }
                var passes = this.allpasses[c];
                for (var k = 0; k < passes.length; k++) {
                    var pass = passes[k], kept = pass.buffer[pass.at];
                    if (Math.abs(kept) < 1e-20) kept = 0;
                    pass.buffer[pass.at] = out + kept * 0.5;
                    if (++pass.at === pass.buffer.length) pass.at = 0;
                    out = kept - out;
                }
                var dry = c === 0 ? left : right;
                output[c][i] = dry * (1 - mix) + out * 3 * mix;
            }
        }
        return true;
    }
}
registerProcessor('wgf-reverb', WgfReverb);
`;
    var url = URL.createObjectURL(new Blob([source], {type: 'application/javascript'}));
    audio.context.audioWorklet.addModule(url).then(function() {
        audio.reverbReady = true;
        if (Module.wgf_audio !== audio) return; /* audio stopped meanwhile */
        audio.effects.forEach(function(e) { if (e.kind === 3) e.rebuild(); }); /* each into its worklet */
        audio.buses.forEach(function(b) { if (b.rewire) b.rewire(); });
    }).catch(function(e) {
        console.warn('wgf_effect: the reverb\'s processor didn\'t load; a reverb lets the sound through (' + e + ')');
    });
})

/* An effect carried into its nodes; made where it is new. kind: 1 a filter, 2 a delay, 3 a reverb. */
EM_JS(void, wgf_audio_js_effect, (int handle, int kind, int filter, double cutoff, double resonance, double time,
                                  double feedback, double room, double damping, double mix), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.context) return;
    audio.effects = audio.effects || new Map();
    var context = audio.context;
    var e = audio.effects.get(handle);
    var settings = {filter: filter, cutoff: cutoff, resonance: resonance, time: time, feedback: feedback, room: room,
                    damping: damping, mix: mix};
    if (!e) {
        e = {kind: kind, settings: settings};
        e.apply = function() {
            var s = e.settings;
            if (e.kind === 1) {
                e.node.type = ['lowpass', 'highpass', 'bandpass'][s.filter];
                e.node.frequency.value = s.cutoff;
                e.node.Q.value = s.filter === 2 ? s.resonance : 20 * Math.log10(s.resonance);
            } else if (e.kind === 2) {
                e.line.delayTime.value = s.time;
                e.back.gain.value = s.feedback;
                e.dry.gain.value = 1 - s.mix;
                e.wet.gain.value = s.mix;
            } else if (e.node) {
                e.node.parameters.get('room').value = s.room;
                e.node.parameters.get('damping').value = s.damping;
                e.node.parameters.get('mix').value = s.mix;
            }
        };
        if (kind === 1) {
            e.node = context.createBiquadFilter();
            e.input = e.output = e.node;
        } else if (kind === 2) {
            e.input = context.createGain();
            e.output = context.createGain();
            e.dry = context.createGain();
            e.sum = context.createGain();
            e.line = context.createDelay(2.0);
            e.back = context.createGain();
            e.wet = context.createGain();
            e.input.connect(e.dry).connect(e.output);
            e.input.connect(e.sum).connect(e.line);
            e.line.connect(e.back).connect(e.sum);
            e.line.connect(e.wet).connect(e.output);
        } else {
            e.input = context.createGain();
            e.output = context.createGain();
            e.rebuild = function() { /* into its worklet, once it has loaded */
                if (e.node || !audio.reverbReady) return;
                e.node = new AudioWorkletNode(context, 'wgf-reverb', {outputChannelCount: [2]});
                e.input.disconnect();
                e.input.connect(e.node).connect(e.output);
                e.apply();
            };
            e.input.connect(e.output); /* through as it is, until then */
            e.rebuild();
        }
        audio.effects.set(handle, e);
    }
    e.settings = settings;
    e.apply();
})

/* A bus's effects, in order (`count` handles at `effects`), between its input and its output. */
EM_JS(void, wgf_audio_js_bus_chain, (int handle, const int *effects, int count), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.context || !audio.buses) return;
    var b = audio.buses.get(handle);
    if (!b) return;
    var chain = [];
    for (var i = 0; i < count; i++) {
        var e = audio.effects && audio.effects.get(HEAP32[(effects >> 2) + i]);
        if (e) chain.push(e);
    }
    b.rewire = function() {
        b.input.disconnect();
        b.chain.forEach(function(e) { e.output.disconnect(); });
        var at = b.input;
        chain.forEach(function(e) {
            at.connect(e.input);
            at = e.output;
        });
        at.connect(b.output);
        b.chain = chain;
    };
    b.rewire();
})

EM_JS(void, wgf_audio_js_effect_free, (int handle), {
    var audio = Module.wgf_audio;
    if (!audio || !audio.effects) return;
    var e = audio.effects.get(handle);
    if (!e) return;
    [e.input, e.output, e.node, e.dry, e.sum, e.line, e.back, e.wet].forEach(function(node) {
        if (node) node.disconnect();
    });
    audio.effects.delete(handle);
})

/* ---- the platform's half ----------------------------------------------------------------- */

static void carry_effect(wgf_handle_t effect)
{
    const wgf_audio_priv_effect_t *e = wgf_audio_priv_effect_record(effect);
    if (e == NULL || e->dying) return;
    wgf_audio_js_effect((int)effect, e->kind, e->filter, e->cutoff, e->resonance, e->time, e->feedback, e->room,
                        e->damping, e->mix);
}

void wgf_audio_priv_platform_effect_chain(wgf_handle_t bus)
{
    wgf_handle_t chain[WGF_AUDIO_PRIV_BUS_EFFECTS];
    int handles[WGF_AUDIO_PRIV_BUS_EFFECTS], count = 0;
    const int length = wgf_audio_priv_effect_chain(wgf_audio_priv_bus_index(bus), chain);
    if (!wgf_audio_priv_is_running()) return; /* carried in as audio starts */
    for (int i = 0; i < length; i++) {
        const wgf_audio_priv_effect_t *e = wgf_audio_priv_effect_record(chain[i]);
        if (e == NULL || !e->enabled) continue;
        carry_effect(chain[i]);
        handles[count++] = (int)chain[i];
    }
    wgf_audio_js_bus_chain((int)bus, handles, count);
}

bool wgf_audio_priv_platform_effect_make(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    (void)effect;
    (void)e; /* its nodes are made as its bus's chain is carried in */
    return true;
}

void wgf_audio_priv_platform_effect_apply(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    (void)e;
    if (wgf_audio_priv_is_running()) carry_effect(effect);
}

void wgf_audio_priv_platform_effect_free(wgf_handle_t effect, wgf_audio_priv_effect_t *e)
{
    (void)e;
    if (wgf_audio_priv_is_running()) wgf_audio_js_effect_free((int)effect);
}

static void carry(wgf_handle_t bus, wgf_handle_t parent, float gain, void *user)
{
    (void)user;
    wgf_audio_js_bus((int)bus, (int)parent, gain);
}

static void carry_buses(void)
{
    if (!wgf_audio_priv_is_running()) return;
    wgf_audio_js_buses_begin();
    wgf_audio_priv_bus_each_handle(carry, NULL);
    wgf_audio_js_buses_end();
}

static void carry_chain(wgf_handle_t bus, wgf_handle_t parent, float gain, void *user)
{
    (void)parent;
    (void)gain;
    (void)user;
    wgf_audio_priv_platform_effect_chain(bus);
}

static void start(void)
{
    (void)wgf_bus_get_master(); /* the buses made, so every voice has its bus's nodes */
    wgf_audio_js_reverb_load();
    carry_buses();
    wgf_audio_priv_bus_each_handle(carry_chain, NULL); /* what was added before audio started */
}

void wgf_audio_priv_platform_effect_hooks(wgf_audio_priv_effect_hooks_t *hooks)
{
    hooks->buses = carry_buses;
    hooks->start = start;
}
