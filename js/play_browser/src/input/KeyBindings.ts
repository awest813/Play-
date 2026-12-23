import { PadButton } from "./PadInput";

export type PadAction = {
    id: string,
    label: string,
    button: PadButton,
    // Where the action pushes: -1 or 1 on an axis, 1 for a button
    value: number,
    // KeyboardEvent.code
    defaultKey: string,
};

export type PadActionGroup = {
    title: string,
    actions: PadAction[],
};

const action = (id: string, label: string, button: PadButton, defaultKey: string, value = 1): PadAction => (
    { id, label, button, value, defaultKey }
);

export const ACTION_GROUPS: PadActionGroup[] = [
    {
        title: "Buttons",
        actions: [
            action("cross", "Cross", PadButton.Cross, "KeyZ"),
            action("circle", "Circle", PadButton.Circle, "KeyX"),
            action("square", "Square", PadButton.Square, "KeyA"),
            action("triangle", "Triangle", PadButton.Triangle, "KeyS"),
            action("start", "Start", PadButton.Start, "Enter"),
            action("select", "Select", PadButton.Select, "Backspace"),
        ],
    },
    {
        title: "D-pad",
        actions: [
            action("up", "Up", PadButton.Up, "ArrowUp"),
            action("down", "Down", PadButton.Down, "ArrowDown"),
            action("left", "Left", PadButton.Left, "ArrowLeft"),
            action("right", "Right", PadButton.Right, "ArrowRight"),
        ],
    },
    {
        title: "Left stick",
        actions: [
            action("leftUp", "Up", PadButton.LeftY, "KeyT", -1),
            action("leftDown", "Down", PadButton.LeftY, "KeyG"),
            action("leftLeft", "Left", PadButton.LeftX, "KeyF", -1),
            action("leftRight", "Right", PadButton.LeftX, "KeyH"),
        ],
    },
    {
        title: "Right stick",
        actions: [
            action("rightUp", "Up", PadButton.RightY, "KeyI", -1),
            action("rightDown", "Down", PadButton.RightY, "KeyK"),
            action("rightLeft", "Left", PadButton.RightX, "KeyJ", -1),
            action("rightRight", "Right", PadButton.RightX, "KeyL"),
        ],
    },
    {
        title: "Shoulders and sticks pressed",
        actions: [
            action("l1", "L1", PadButton.L1, "Digit1"),
            action("l2", "L2", PadButton.L2, "Digit2"),
            action("l3", "L3", PadButton.L3, "Digit3"),
            action("r1", "R1", PadButton.R1, "Digit8"),
            action("r2", "R2", PadButton.R2, "Digit9"),
            action("r3", "R3", PadButton.R3, "Digit0"),
        ],
    },
];

export const ACTIONS: PadAction[] = ACTION_GROUPS.reduce((all: PadAction[], group) => all.concat(group.actions), []);

// The key of each action; "" for none
export type KeyBindings = Record<string, string>;

export function defaultKeyBindings(): KeyBindings {
    const bindings: KeyBindings = {};
    ACTIONS.forEach(({ id, defaultKey }) => {
        bindings[id] = defaultKey;
    });
    return bindings;
}

// What was stored may be from another version: only what makes sense is used.
export function readKeyBindings(stored: unknown): KeyBindings {
    const bindings = defaultKeyBindings();
    if(stored && typeof stored === "object") {
        ACTIONS.forEach(({ id }) => {
            const key = (stored as Record<string, unknown>)[id];
            if(typeof key === "string") {
                bindings[id] = key;
            }
        });
    }
    return bindings;
}

// A key does one thing: an action that had it loses it.
export function bindKey(bindings: KeyBindings, id: string, key: string): KeyBindings {
    const next: KeyBindings = {};
    Object.keys(bindings).forEach((other) => {
        next[other] = bindings[other] === key ? "" : bindings[other];
    });
    next[id] = key;
    return next;
}

// Keys that aren't bound themselves stand for these.
function alias(code: string) {
    return code === "NumpadEnter" ? "Enter" : code.replace(/^Numpad(\d)$/, "Digit$1");
}

export function findAction(bindings: KeyBindings, code: string): PadAction | null {
    const find = (key: string) => ACTIONS.filter(({ id }) => bindings[id] === key)[0] || null;
    return find(code) || find(alias(code));
}

// Tab moves the focus, Escape closes things, and function keys and modifiers
// belong to the browser and to the page.
export function canBindKey(code: string) {
    return code !== "" && !/^(Tab|Escape|F\d+|(Control|Alt|Meta|OS)(Left|Right)?|ContextMenu)$/.test(code);
}

const KEY_LABELS: Record<string, string> = {
    ArrowUp: "↑", ArrowDown: "↓", ArrowLeft: "←", ArrowRight: "→",
    Minus: "-", Equal: "=", BracketLeft: "[", BracketRight: "]", Backslash: "\\",
    Semicolon: ";", Quote: "'", Backquote: "`", Comma: ",", Period: ".", Slash: "/",
    ShiftLeft: "Left Shift", ShiftRight: "Right Shift",
};

export function keyLabel(code: string) {
    if(code === "") {
        return "None";
    }
    return KEY_LABELS[code] || code.replace(/^(Key|Digit)(?=.$)/, "").replace(/^Numpad/, "Num ");
}
