import { PadButton, PadInput, BUTTON_COUNT, isAxis } from "./PadInput";

// The buttons of a controller with the "standard" layout, in its order
// (https://w3c.github.io/gamepad/#remapping). They go by position: the bottom
// button is Cross on every controller.
const STANDARD_BUTTONS = [
    PadButton.Cross, PadButton.Circle, PadButton.Square, PadButton.Triangle,
    PadButton.L1, PadButton.R1, PadButton.L2, PadButton.R2,
    PadButton.Select, PadButton.Start, PadButton.L3, PadButton.R3,
    PadButton.Up, PadButton.Down, PadButton.Left, PadButton.Right,
];
const STANDARD_AXES = [PadButton.LeftX, PadButton.LeftY, PadButton.RightX, PadButton.RightY];

// Sticks don't come back exactly to the middle.
const DEAD_ZONE = 0.12;

export function connectedGamepads(): Gamepad[] {
    if(typeof navigator.getGamepads !== "function") {
        return [];
    }
    return Array.from(navigator.getGamepads()).filter((gamepad): gamepad is Gamepad => gamepad !== null && gamepad.connected);
}

// "Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 09cc)"
export function gamepadName(gamepad: Gamepad) {
    return gamepad.id.replace(/\s*\(.*$/, "").replace(/^[\da-f]{4}-[\da-f]{4}-/i, "") || "Controller";
}

export function withoutDeadZone(x: number, y: number): [number, number] {
    const length = Math.sqrt(x * x + y * y);
    if(length <= DEAD_ZONE) {
        return [0, 0];
    }
    const scale = Math.min(1, (length - DEAD_ZONE) / (1 - DEAD_ZONE)) / length;
    return [x * scale, y * scale];
}

// Every controller plays the first pad.
export function readGamepads(pad: PadInput, gamepads: Gamepad[]) {
    const values: number[] = new Array(BUTTON_COUNT).fill(0);
    gamepads.forEach((gamepad) => {
        STANDARD_BUTTONS.forEach((button, index) => {
            const state = gamepad.buttons[index];
            if(state) {
                values[button] = Math.max(values[button], state.value, state.pressed ? 0.5 : 0);
            }
        });
        for(let stick = 0; stick < 4; stick += 2) {
            const position = withoutDeadZone(gamepad.axes[stick] || 0, gamepad.axes[stick + 1] || 0);
            position.forEach((value, index) => {
                const axis = STANDARD_AXES[stick + index];
                if(Math.abs(value) > Math.abs(values[axis])) {
                    values[axis] = value;
                }
            });
        }
    });
    values.forEach((value, button) => {
        // Most games only look at whether a button is pressed at all.
        const isNoise = !isAxis(button) && value < 0.05;
        pad.set("gamepad", button, isNoise ? 0 : value);
    });
}

// Reads the controllers at each frame the page draws. Returns what stops it.
export function pollGamepads(pad: PadInput): () => void {
    let request = 0;
    const poll = () => {
        readGamepads(pad, connectedGamepads());
        request = window.requestAnimationFrame(poll);
    };
    request = window.requestAnimationFrame(poll);
    return () => {
        window.cancelAnimationFrame(request);
        pad.release("gamepad");
    };
}
