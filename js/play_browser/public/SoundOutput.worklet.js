// Plays the ring buffer that the emulator fills (SOUND_RING in SH_WebAudio.cpp).
// Runs on the browser's sound thread, and is loaded by SoundOutput.ts.

const WRITE_POSITION = 0;
const READ_POSITION = 1;
const UNDERRUN_COUNT = 2;
const HEADER_INTS = 4;

class SoundOutputProcessor extends AudioWorkletProcessor {
    constructor(options) {
        super();
        // The emulator's memory can grow, but the start of it stays the same.
        const { memory, ringAddress, ringFrames } = options.processorOptions;
        this.ringFrames = ringFrames;
        this.header = new Int32Array(memory, ringAddress, HEADER_INTS);
        this.samples = new Int16Array(memory, ringAddress + (HEADER_INTS * 4), ringFrames * 2);
        this.started = false;
    }

    process(inputs, outputs) {
        const [left, right] = outputs[0];
        const frames = left.length;
        const readPosition = Atomics.load(this.header, READ_POSITION);
        const available = (Atomics.load(this.header, WRITE_POSITION) - readPosition) | 0;
        const count = Math.min(frames, available);
        for(let i = 0; i < count; i++) {
            const index = ((readPosition + i) & (this.ringFrames - 1)) * 2;
            left[i] = this.samples[index] / 32768;
            right[i] = this.samples[index + 1] / 32768;
        }
        // The rest is already silent.
        if(count < frames && this.started) {
            Atomics.add(this.header, UNDERRUN_COUNT, 1);
        }
        this.started = count === frames;
        if(count > 0) {
            Atomics.store(this.header, READ_POSITION, (readPosition + count) | 0);
            Atomics.notify(this.header, READ_POSITION);
        }
        return true;
    }
}

registerProcessor("sound-output", SoundOutputProcessor);
