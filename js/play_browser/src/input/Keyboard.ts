import { KeyBindings, findAction, PadAction, ACTIONS } from "./KeyBindings";
import { PadButton, PadInput } from "./PadInput";

// Whether a key is for the button or field of the page that has the focus.
// Buttons only use a few: the others are still the game's after a click on one.
export function isForPage(target: EventTarget | null, code: string) {
    const control = target instanceof Element ? target.closest("button, input, select, textarea, a[href], summary") : null;
    if(!control) {
        return false;
    }
    const isButton = control.matches("button:not([role=radio]), input[type=checkbox], a[href], summary");
    return !isButton || /^(Enter|NumpadEnter|Space|Tab)$/.test(code);
}

export class Keyboard {
    // What each held key does, in case it's bound to something else before
    // it's released
    private held: Record<string, PadAction> = {};

    constructor(private pad: PadInput, public bindings: KeyBindings) {
    }

    // Whether the key is one of the pad's
    keyDown(event: KeyboardEvent): boolean {
        if(event.ctrlKey || event.altKey || event.metaKey || isForPage(event.target, event.code)) {
            return false;
        }
        const action = findAction(this.bindings, event.code);
        if(!action) {
            return false;
        }
        if(!event.repeat) {
            this.held[event.code] = action;
            this.update(action.button);
        }
        return true;
    }

    // Wherever the focus went since: a key must never stay pressed.
    keyUp(event: KeyboardEvent) {
        const action = this.held[event.code];
        if(action) {
            delete this.held[event.code];
            this.update(action.button);
        }
    }

    release() {
        this.held = {};
        this.pad.release("keyboard");
    }

    // Opposite directions cancel out.
    private update(button: PadButton) {
        const pressed = Object.keys(this.held).map((code) => this.held[code]);
        const value = ACTIONS
            .filter((action) => action.button === button && pressed.indexOf(action) !== -1)
            .reduce((sum, action) => sum + action.value, 0);
        this.pad.set("keyboard", button, value);
    }
}
