import { PadButton, PadInput } from './PadInput';
import { bindKey, canBindKey, defaultKeyBindings, findAction, keyLabel, readKeyBindings } from './KeyBindings';
import { Keyboard } from './Keyboard';
import { gamepadName, readGamepads } from './Gamepads';

function setup() {
  const send = jest.fn();
  const pad = new PadInput(send);
  return { send, pad, keyboard: new Keyboard(pad, defaultKeyBindings()) };
}

const key = (code: string, options: KeyboardEventInit = {}) => new KeyboardEvent('keydown', { code, ...options });

function gamepad(pressed: Record<number, number>, axes = [0, 0, 0, 0]) {
  const buttons = Array.from({ length: 17 }, (_, index) => ({ pressed: (pressed[index] || 0) > 0.5, value: pressed[index] || 0 }));
  return { id: 'Test', connected: true, buttons, axes } as unknown as Gamepad;
}

test('sends a button only when it changes', () => {
  const { send, pad } = setup();
  pad.set('keyboard', PadButton.Cross, 1);
  pad.set('keyboard', PadButton.Cross, 1);
  pad.set('keyboard', PadButton.Cross, 0);
  expect(send.mock.calls).toEqual([[PadButton.Cross, 0xFF], [PadButton.Cross, 0]]);
});

test('keeps a button pressed until every source released it', () => {
  const { send, pad } = setup();
  pad.set('keyboard', PadButton.Cross, 1);
  pad.set('touch', PadButton.Cross, 1);
  pad.release('keyboard');
  expect(send).toHaveBeenCalledTimes(1);
  pad.release('touch');
  expect(send).toHaveBeenLastCalledWith(PadButton.Cross, 0);
});

test('covers the whole range of a stick', () => {
  const { send, pad } = setup();
  [-1, 1, 0].forEach((value) => pad.set('gamepad', PadButton.LeftX, value));
  expect(send.mock.calls.map(([, value]) => value)).toEqual([0, 0xFF, 0x7F]);
});

test('turns keys into sticks, and opposite ones cancel out', () => {
  const { send, keyboard } = setup();
  expect(keyboard.keyDown(key('KeyF'))).toBe(true);
  expect(send).toHaveBeenLastCalledWith(PadButton.LeftX, 0);
  keyboard.keyDown(key('KeyH'));
  expect(send).toHaveBeenLastCalledWith(PadButton.LeftX, 0x7F);
  keyboard.keyUp(key('KeyF'));
  expect(send).toHaveBeenLastCalledWith(PadButton.LeftX, 0xFF);
});

test('leaves the browser its shortcuts and other keys', () => {
  const { send, keyboard } = setup();
  expect(keyboard.keyDown(key('KeyS', { ctrlKey: true }))).toBe(false);
  expect(keyboard.keyDown(key('Tab'))).toBe(false);
  expect(send).not.toHaveBeenCalled();
});

test('releases a held key that was bound to something else since', () => {
  const { send, keyboard } = setup();
  keyboard.keyDown(key('KeyZ'));
  keyboard.bindings = bindKey(keyboard.bindings, 'cross', 'KeyQ');
  keyboard.keyUp(key('KeyZ'));
  expect(send).toHaveBeenLastCalledWith(PadButton.Cross, 0);
});

test('gives a key to one button only', () => {
  const bindings = bindKey(defaultKeyBindings(), 'circle', 'KeyZ');
  expect(bindings.circle).toBe('KeyZ');
  expect(bindings.cross).toBe('');
  expect(findAction(bindings, 'KeyZ')?.id).toBe('circle');
});

test('uses the numpad like the other digits unless it is bound', () => {
  let bindings = defaultKeyBindings();
  expect(findAction(bindings, 'Numpad1')?.id).toBe('l1');
  expect(findAction(bindings, 'NumpadEnter')?.id).toBe('start');
  bindings = bindKey(bindings, 'cross', 'Numpad1');
  expect(findAction(bindings, 'Numpad1')?.id).toBe('cross');
  expect(findAction(bindings, 'Digit1')?.id).toBe('l1');
});

test('uses only what makes sense of the stored keys', () => {
  const bindings = readKeyBindings({ cross: 'KeyQ', circle: 5, other: 'KeyW' });
  expect(bindings).toEqual({ ...defaultKeyBindings(), cross: 'KeyQ' });
  expect(readKeyBindings('nonsense')).toEqual(defaultKeyBindings());
});

test('keeps some keys for the page', () => {
  ['Tab', 'Escape', 'F2', 'F11', 'ControlLeft', 'AltRight', 'MetaLeft', ''].forEach((code) => expect(canBindKey(code)).toBe(false));
  ['KeyF', 'Space', 'ShiftLeft', 'Numpad5', 'ArrowUp'].forEach((code) => expect(canBindKey(code)).toBe(true));
});

test('names keys', () => {
  expect(['KeyZ', 'Digit1', 'ArrowUp', 'Numpad4', 'Enter', ''].map(keyLabel)).toEqual(['Z', '1', '↑', 'Num 4', 'Enter', 'None']);
});

test('reads controllers', () => {
  const { send, pad } = setup();
  readGamepads(pad, [gamepad({ 0: 1, 7: 0.5, 12: 1 }, [0.05, -0.05, 0, 1])]);
  const values: Record<number, number> = {};
  send.mock.calls.forEach(([button, value]) => {
    values[button] = value;
  });
  // The left stick is close enough to the middle.
  expect(values).toEqual({ [PadButton.Cross]: 0xFF, [PadButton.R2]: 128, [PadButton.Up]: 0xFF, [PadButton.RightY]: 0xFF });

  readGamepads(pad, []);
  expect(send).toHaveBeenCalledWith(PadButton.Cross, 0);
  expect(send).toHaveBeenCalledWith(PadButton.RightY, 0x7F);
});

test('names controllers', () => {
  const name = (id: string) => gamepadName({ id } as Gamepad);
  expect(name('Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: 09cc)')).toBe('Wireless Controller');
  expect(name('045e-028e-Microsoft X-Box 360 pad')).toBe('Microsoft X-Box 360 pad');
  expect(name('')).toBe('Controller');
});
