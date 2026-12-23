// The first pad, put together from everything that can press its buttons: the
// keyboard, controllers and the screen.

// In the order of PS2::CControllerInfo::BUTTON.
export enum PadButton {
    LeftX, LeftY, RightX, RightY,
    Up, Down, Left, Right,
    Select, Start,
    Square, Triangle, Circle, Cross,
    L1, L2, L3, R1, R2, R3,
}

export const BUTTON_COUNT = PadButton.R3 + 1;

export type PadSource = "keyboard" | "gamepad" | "touch";

export function isAxis(button: PadButton) {
    return button <= PadButton.RightY;
}

// 0x7F is the middle.
function axisToNative(value: number) {
    return value < 0 ? Math.round(0x7F + value * 0x7F) : Math.round(0x7F + value * 0x80);
}

export class PadInput {
    private sources: Record<PadSource, number[]> = {
        keyboard: new Array(BUTTON_COUNT).fill(0),
        gamepad: new Array(BUTTON_COUNT).fill(0),
        touch: new Array(BUTTON_COUNT).fill(0),
    };
    private sent: number[] = [];

    constructor(private send: (button: PadButton, value: number) => void) {
        for(let button = 0; button < BUTTON_COUNT; button++) {
            this.sent.push(this.nativeValue(button));
        }
    }

    // A button's value is from 0 to 1, and an axis's from -1 (left, up) to 1.
    set(source: PadSource, button: PadButton, value: number) {
        const minimum = isAxis(button) ? -1 : 0;
        this.sources[source][button] = Math.max(minimum, Math.min(1, value || 0));
        this.update(button);
    }

    release(source: PadSource) {
        for(let button = 0; button < BUTTON_COUNT; button++) {
            this.set(source, button, 0);
        }
    }

    releaseAll() {
        this.release("keyboard");
        this.release("gamepad");
        this.release("touch");
    }

    // The source that pushes the furthest wins.
    private nativeValue(button: PadButton) {
        const { keyboard, gamepad, touch } = this.sources;
        const value = [keyboard[button], gamepad[button], touch[button]]
            .reduce((best, next) => Math.abs(next) > Math.abs(best) ? next : best, 0);
        return isAxis(button) ? axisToNative(value) : Math.round(value * 0xFF);
    }

    private update(button: PadButton) {
        const value = this.nativeValue(button);
        if(value !== this.sent[button]) {
            this.sent[button] = value;
            this.send(button, value);
        }
    }
}
