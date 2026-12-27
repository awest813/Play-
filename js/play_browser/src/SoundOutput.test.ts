import fs from "fs";
import path from "path";
import SoundOutput from "./SoundOutput";

const WORKLET_PATH = path.join(__dirname, "..", "public", "SoundOutput.worklet.js");
const RING_ADDRESS = 64;
const RING_FRAMES = 256;
const HEADER_INTS = 4;

// Jest's environment has no SharedArrayBuffer views to notify, but plain
// buffers do for everything else.
function makeProcessor(memory: ArrayBuffer) {
    let Processor: any;
    // eslint-disable-next-line no-new-func
    new Function("AudioWorkletProcessor", "registerProcessor", fs.readFileSync(WORKLET_PATH, "utf8"))(
        class {},
        (name: string, type: any) => {
            expect(name).toBe("sound-output");
            Processor = type;
        });
    return new Processor({ processorOptions: { memory, ringAddress: RING_ADDRESS, ringFrames: RING_FRAMES } });
}

function setUpRing() {
    const memory = new ArrayBuffer(RING_ADDRESS + (HEADER_INTS * 4) + (RING_FRAMES * 4));
    const header = new Int32Array(memory, RING_ADDRESS, HEADER_INTS);
    const samples = new Int16Array(memory, RING_ADDRESS + (HEADER_INTS * 4));
    return { memory, header, samples };
}

function play(processor: any, frames = 128) {
    const outputs = [[new Float32Array(frames), new Float32Array(frames)]];
    expect(processor.process([], outputs)).toBe(true);
    return outputs[0];
}

test("the worklet plays the ring on past its end, and past the largest position", () => {
    const { memory, header, samples } = setUpRing();
    const start = -100;
    header[0] = start + 200;
    header[1] = start;
    for(let i = 0; i < 200; i++) {
        const index = ((start + i) & (RING_FRAMES - 1)) * 2;
        samples[index] = i;
        samples[index + 1] = -i;
    }
    const processor = makeProcessor(memory);
    const [left, right] = play(processor);
    expect(left[0]).toBe(0);
    expect(left[127]).toBe(127 / 32768);
    expect(right[127]).toBe(-127 / 32768);
    expect(header[1]).toBe(28);
    expect(header[2]).toBe(0);

    // 72 more, then silence
    const [last] = play(processor);
    expect(last[71]).toBe(199 / 32768);
    expect(last[72]).toBe(0);
    expect(header[1]).toBe(100);
    expect(header[2]).toBe(1);

    // Running out counts once
    play(processor);
    expect(header[1]).toBe(100);
    expect(header[2]).toBe(1);
});

function setUpAudio(addModule = jest.fn().mockResolvedValue(undefined)) {
    const gain = { gain: { value: 1, setTargetAtTime: jest.fn() }, connect: jest.fn() };
    const context = {
        state: "suspended", currentTime: 0, destination: {}, audioWorklet: { addModule },
        createGain: () => gain, resume: jest.fn().mockResolvedValue(undefined),
    };
    const node = { connect: jest.fn() };
    (window as any).AudioContext = jest.fn(() => context);
    (window as any).AudioWorkletNode = jest.fn(() => node);
    return { context, gain, node };
}

test("the page plays the emulator's ring", async () => {
    const { context, gain, node } = setUpAudio();
    const memory = new ArrayBuffer(16);
    const output = new SoundOutput({ HEAP32: new Int32Array(memory) }, "http://localhost/worklet.js");
    expect(output.isBlocked()).toBe(false);
    output.resume();
    output.setVolume(0.25);

    await output.start(64, 8192, 44100);
    expect((window as any).AudioContext).toHaveBeenCalledWith(expect.objectContaining({ sampleRate: 44100 }));
    expect(context.audioWorklet.addModule).toHaveBeenCalledWith("http://localhost/worklet.js");
    expect((window as any).AudioWorkletNode).toHaveBeenCalledWith(context, "sound-output", expect.objectContaining({
        processorOptions: { memory, ringAddress: 64, ringFrames: 8192 },
    }));
    expect(node.connect).toHaveBeenCalledWith(gain);
    expect(gain.gain.value).toBe(0.25);

    expect(output.isBlocked()).toBe(true);
    output.resume();
    expect(context.resume).toHaveBeenCalledTimes(1);
    context.state = "running";
    expect(output.isBlocked()).toBe(false);
    output.resume();
    expect(context.resume).toHaveBeenCalledTimes(1);
    output.setVolume(1);
    expect(gain.gain.setTargetAtTime).toHaveBeenCalledWith(1, 0, 0.01);
});

test("a game goes on when the sound can't be started", async () => {
    const warn = jest.spyOn(console, "warn").mockImplementation(() => {});
    setUpAudio(jest.fn().mockRejectedValue(new Error("No worklets")));
    await new SoundOutput({ HEAP32: new Int32Array(4) }, "worklet.js").start(0, 8192, 44100);
    expect(warn).toHaveBeenCalled();
    warn.mockRestore();
});
