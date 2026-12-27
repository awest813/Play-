// Plays the emulator's sound. The emulator fills a ring buffer in its memory
// (SH_WebAudio.cpp), and SoundOutput.worklet.js reads it on the browser's own
// sound thread, so a busy page doesn't interrupt it.
export default class SoundOutput {
    private module: any;
    private workletUrl: string;
    private context: AudioContext | null = null;
    private gain: GainNode | null = null;
    private volume = 1;

    constructor(module: any, workletUrl: string) {
        this.module = module;
        this.workletUrl = workletUrl;
    }

    // Called by the emulator, which always uses the same ring.
    async start(ringAddress: number, ringFrames: number, sampleRate: number) {
        if(this.context) {
            return;
        }
        try {
            const context = new AudioContext({ sampleRate, latencyHint: "interactive" });
            this.context = context;
            this.gain = context.createGain();
            this.gain.gain.value = this.volume;
            this.gain.connect(context.destination);
            await context.audioWorklet.addModule(this.workletUrl);
            const node = new AudioWorkletNode(context, "sound-output", {
                numberOfInputs: 0,
                outputChannelCount: [2],
                processorOptions: { memory: this.module.HEAP32.buffer, ringAddress, ringFrames },
            });
            node.connect(this.gain);
        } catch(error) {
            // A game without sound is better than none.
            console.warn("Could not start the sound.", error);
        }
    }

    // From 0 to 1
    setVolume(volume: number) {
        this.volume = volume;
        if(this.context && this.gain) {
            // Not at once, which can be heard as a click
            this.gain.gain.setTargetAtTime(volume, this.context.currentTime, 0.01);
        }
    }

    // Browsers keep a page silent until it's clicked, and phones also stop its
    // sound for a call. Has to be called from a click or a key.
    resume() {
        const context = this.context;
        if(context && context.state !== "running" && context.state !== "closed") {
            context.resume().catch(() => {});
        }
    }

    isBlocked() {
        return this.context?.state === "suspended";
    }
}
