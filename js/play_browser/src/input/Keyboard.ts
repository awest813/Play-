import { KeyBindings, findAction, PadAction, ACTIONS } from "./KeyBindings";
import { PadButton, PadInput } from "./PadInput";

// Keys pressed in a field or on a button of the page are for it.
export function isPageControl(target: EventTarget | null) {
    return target instanceof Element && target.closest("button, input, select, textarea, a[href], summary") !== null;
}

export class Keyboard {
    // What each held key does, in case it's bound to something else before
    // it's released
    private held: Record<string, PadAction> = {};

    constructor(private pad: PadInput, public bindings: KeyBindings) {
    }

    // Whether the key is one of the pad's
    keyDown(event: KeyboardEvent): boolean {
        if(event.ctrlKey || event.altKey || event.metaKey || isPageControl(event.target)) {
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
