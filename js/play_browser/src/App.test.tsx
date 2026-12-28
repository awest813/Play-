import { act, fireEvent, render, screen, waitFor, within } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { Provider } from 'react-redux';
import App from './App';
import { createPlayStore, init, installPossible, newVersionFound } from './Actions';
import { PadButton } from './input/PadInput';
import { PlayModule, initPlayModule, isSoundBlocked, watchForCrashes } from './PlayModule';
import { install, startNewVersion } from './Offline';
import { TextDecoder } from 'util';

jest.mock('./PlayModule', () => ({
  PlayModule: { discImageDevice: {}, FS: {} },
  initPlayModule: jest.fn(),
  watchForCrashes: jest.fn(),
  resumeSound: jest.fn(),
  isSoundBlocked: jest.fn(),
}));

jest.mock('./Offline', () => ({ install: jest.fn(), startNewVersion: jest.fn() }));

// jsdom has none.
(global as any).TextDecoder = TextDecoder;

const QUERY = 0, SAVE = 1, LOAD = 2, EXPORT = 3, IMPORT = 4, DELETE = 5;
const CARD_QUERY = 6, CARD_EXPORT = 7, CARD_IMPORT = 8, CARD_DELETE = 9;

const SETTINGS = [
  { id: 'general', label: 'General', settings: [
    { key: 'ps2.limitframerate', type: 'boolean', label: 'Cap frame rate', help: '', value: 1, default: 1 },
  ] },
  { id: 'video', label: 'Video', settings: [
    { key: 'renderer.opengl.resfactor', type: 'integer', label: 'Resolution', help: 'How fine it is.', value: 1, default: 1,
      choices: [{ value: 1, label: '1x' }, { value: 2, label: '2x' }] },
    { key: 'renderer.vulkan.basicfeatures', type: 'boolean', label: 'Vulkan only', help: '', value: 0, default: 0 },
  ] },
  { id: 'arcade', label: 'Arcade', settings: [
    { key: 'arcade.port', type: 'integer', label: 'Port', help: '', value: 1, default: 1, minimum: 0, maximum: 9, step: 1 },
  ] },
];

// The saves the emulator has
let stored: number[];

// The saves on the memory cards, as the emulator tells
let onCards: { card: number, id: string, title: string, size: number }[];

const hex = (bytes: number[]) => bytes.map((byte) => byte.toString(16).padStart(2, '0')).join('');
const text = (value: string) => hex(Array.from(value, (letter) => letter.charCodeAt(0)));

function slots(problem = '') {
  return JSON.stringify(Array.from({ length: 10 }, (_, slot) => ({
    slot, name: `GAME.st${slot}.zip`, exists: stored.indexOf(slot) !== -1, problem: stored.indexOf(slot) !== -1 ? problem : '', thumbnail: '',
  })));
}

const answer = (action: number, success: number, message: string) => PlayModule.onStateResult(action, success, message);

beforeEach(() => {
  window.localStorage.clear();
  stored = [];
  onCards = [];
  // resetMocks drops implementations before each test.
  (initPlayModule as jest.Mock).mockImplementation(() => Promise.resolve(true));
  Object.assign(PlayModule, {
    getFrames: jest.fn(() => 60),
    clearStats: jest.fn(),
    bootElf: jest.fn(() => PlayModule.onBootResult(1, '')),
    bootDiscImage: jest.fn(() => PlayModule.onBootResult(1, '')),
    pauseGame: jest.fn(() => PlayModule.onRunningStateChange(0)),
    resumeGame: jest.fn(() => PlayModule.onRunningStateChange(1)),
    setPictureSize: jest.fn(),
    soundOutput: { setVolume: jest.fn() },
    setPadInput: jest.fn(),
    getSettings: jest.fn(() => JSON.stringify(SETTINGS)),
    setSetting: jest.fn(),
    queryStateSlots: jest.fn(() => answer(QUERY, 1, slots())),
    saveStateSlot: jest.fn((slot: number) => {
      stored.push(slot);
      answer(SAVE, 1, '');
    }),
    loadStateSlot: jest.fn(() => answer(LOAD, 1, '')),
    exportStateSlot: jest.fn(() => answer(EXPORT, 1, '/work/export.zip')),
    importState: jest.fn((_: string, slot: number) => {
      stored.push(slot);
      answer(IMPORT, 1, '');
    }),
    deleteStateSlot: jest.fn((slot: number) => {
      stored = stored.filter((other) => other !== slot);
      answer(DELETE, 1, '');
    }),
    queryCardSaves: jest.fn(() => answer(CARD_QUERY, 1, JSON.stringify(onCards))),
    exportCardSave: jest.fn(() => answer(CARD_EXPORT, 1, '/work/export.psu')),
    importCardSaves: jest.fn((_: string, card: number, replace: number) => {
      const id = text('BASLUS-1');
      const existing = onCards.some((save) => save.card === card && save.id === id) ? [id] : [];
      const imported = existing.length === 0 || replace !== 0;
      if(imported) {
        onCards = [...onCards.filter((save) => save.id !== id), { card, id, title: text('First Game'), size: 5000 }];
      }
      answer(CARD_IMPORT, 1, JSON.stringify({ imported, ids: [id], existing }));
    }),
    deleteCardSave: jest.fn((card: number, id: string) => {
      onCards = onCards.filter((save) => save.card !== card || save.id !== id);
      answer(CARD_DELETE, 1, '');
    }),
    onBootResult: null,
    onStateResult: null,
    onRunningStateChange: null,
    discImageDevice: { setFile: jest.fn() },
    FS: {
      mkdir: jest.fn(),
      open: jest.fn(() => 1),
      write: jest.fn(),
      close: jest.fn(),
      unlink: jest.fn(),
      readFile: jest.fn(() => new Uint8Array([9, 8, 7, 6])),
    },
  });
});

afterEach(() => {
  jest.restoreAllMocks();
});

function setupApp() {
  const store = createPlayStore();
  render(
    <Provider store={store}>
      <App />
    </Provider>
  );
  return store;
}

const gameInput = () => screen.getByLabelText('Open a game') as HTMLInputElement;
const button = (name: string) => screen.getByRole('button', { name });
const isRunning = () => waitFor(() => expect(button('Save')).toBeEnabled());

async function setupReady() {
  const store = setupApp();
  store.dispatch(init());
  await waitFor(() => expect(gameInput()).toBeEnabled());
  return store;
}

const openFile = (name: string, contents = [1, 2, 3, 4]) => userEvent.upload(gameInput(), new File([Uint8Array.from(contents)], name));

async function setupGame() {
  const store = await setupReady();
  openFile('game.iso');
  await isRunning();
  return store;
}

const zip = (name: string) => new File([Uint8Array.from([0x50, 0x4b, 0x03, 0x04, 1])], name);

test('waits for the module', () => {
  setupApp();
  expect(screen.getByText('Getting ready...')).toBeDisabled();
  expect(screen.queryByRole('region', { name: 'Game' })).not.toBeInTheDocument();
  // The emulator needs it before a game starts.
  expect(document.getElementById('outputCanvas')).toBeInTheDocument();
});

test('explains when the browser cannot run the emulator', async () => {
  (initPlayModule as jest.Mock).mockImplementation(() => Promise.reject(new Error('This browser cannot draw WebGL2 from a worker.')));
  setupApp().dispatch(init());
  expect(await screen.findByRole('alert')).toHaveTextContent("Play can't run here");
  expect(screen.getByRole('alert')).toHaveTextContent('WebGL2 from a worker');
  expect(screen.queryByLabelText('Open a game')).not.toBeInTheDocument();
});

test('boots an elf from the virtual filesystem', async () => {
  await setupReady();
  openFile('demo.ELF');
  await isRunning();
  expect(screen.getByRole('status')).toHaveTextContent('Running.');
  expect(PlayModule.FS.open).toHaveBeenCalledWith('/work/demo.ELF', 'w+');
  expect(PlayModule.bootElf).toHaveBeenCalledWith('/work/demo.ELF');
  expect(PlayModule.bootDiscImage).not.toHaveBeenCalled();
  expect(document.title).toBe('demo.ELF - Play');
  // The same file can be chosen again.
  expect(gameInput().value).toBe('');
});

test('sends disc images to the disc device', async () => {
  await setupGame();
  expect(PlayModule.discImageDevice.setFile).toHaveBeenCalledWith(expect.objectContaining({ name: 'game.iso' }));
  expect(PlayModule.bootDiscImage).toHaveBeenCalledWith('game.iso');
});

test.each([
  ['noext', 'File name must have an extension.'],
  ['notes.txt', 'Supported files are ISO, CSO, CHD, ISZ, BIN, and ELF.'],
])('stays on the start page for %s', async (name, message) => {
  await setupReady();
  openFile(name);
  expect(await screen.findByRole('alert')).toHaveTextContent(message);
  expect(gameInput()).toBeEnabled();
  expect(screen.queryByText(name)).not.toBeInTheDocument();
  expect(PlayModule.bootElf).not.toHaveBeenCalled();
  expect(PlayModule.bootDiscImage).not.toHaveBeenCalled();
});

test('stays on the start page when an ELF cannot be read', async () => {
  PlayModule.FS.open.mockImplementation(() => {
    throw new Error('Failed to read ELF.');
  });
  await setupReady();
  openFile('bad.elf');
  expect(await screen.findByRole('alert')).toHaveTextContent('Failed to read ELF.');
  expect(PlayModule.bootElf).not.toHaveBeenCalled();
});

test('goes back to the start page when the emulator cannot start a game', async () => {
  await setupGame();
  PlayModule.bootDiscImage.mockImplementation(() => PlayModule.onBootResult(0, 'No SYSTEM.CNF file found.'));
  openFile('bad.iso');
  userEvent.click(button('Open it'));
  expect(await screen.findByRole('alert')).toHaveTextContent('No SYSTEM.CNF file found.');
  expect(gameInput()).toBeEnabled();
  expect(screen.queryByRole('button', { name: 'Save' })).not.toBeInTheDocument();
});

test('keeps a running game when the next file cannot be opened', async () => {
  await setupGame();
  openFile('notes.txt');
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Supported files are'));
  PlayModule.FS.open.mockImplementation(() => {
    throw new Error('Failed to read ELF.');
  });
  openFile('bad.elf');
  userEvent.click(button('Open it'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Failed to read ELF.'));
  expect(screen.getByText('game.iso')).toBeInTheDocument();
  expect(button('Save')).toBeEnabled();
  expect(PlayModule.bootDiscImage).toHaveBeenCalledTimes(1);
});

test('opens what is dropped anywhere on the page', async () => {
  await setupReady();
  fireEvent.drop(document.body, { dataTransfer: { files: [new File(['x'], 'drop.iso')] } });
  await isRunning();
  expect(PlayModule.bootDiscImage).toHaveBeenCalledWith('drop.iso');

  // A save loads into the running game.
  fireEvent.drop(document.body, { dataTransfer: { files: [zip('brought.zip')] } });
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Loaded the save, and kept it in slot 1.'));
  expect(PlayModule.importState).toHaveBeenCalledWith('/work/import.zip', 0);
  expect(PlayModule.bootDiscImage).toHaveBeenCalledTimes(1);
});

test('pauses and resumes', async () => {
  await setupGame();
  userEvent.click(button('Pause'));
  expect(PlayModule.pauseGame).toHaveBeenCalled();
  userEvent.click(button('Resume the game'));
  expect(PlayModule.resumeGame).toHaveBeenCalled();
  expect(button('Pause')).toBeEnabled();
  fireEvent.keyDown(document.body, { code: 'KeyP' });
  expect(button('Resume')).toBeEnabled();
});

test('pauses while the page is hidden, but does not resume what the player paused', async () => {
  const hidden = jest.spyOn(document, 'hidden', 'get');
  const setHidden = (value: boolean) => {
    hidden.mockReturnValue(value);
    fireEvent(document, new Event('visibilitychange'));
  };
  await setupGame();
  setHidden(true);
  expect(button('Resume')).toBeInTheDocument();
  setHidden(false);
  expect(button('Pause')).toBeInTheDocument();

  userEvent.click(button('Pause'));
  setHidden(true);
  setHidden(false);
  expect(button('Resume')).toBeInTheDocument();
});

test('asks before it starts a game over', async () => {
  await setupGame();
  userEvent.click(button('Restart'));
  // The game waits for the answer, and doesn't get the keys.
  expect(PlayModule.pauseGame).toHaveBeenCalledTimes(1);
  fireEvent.keyDown(document.body, { code: 'KeyP' });
  expect(PlayModule.resumeGame).not.toHaveBeenCalled();
  fireEvent.keyDown(button('Start over'), { key: 'Escape' });
  expect(PlayModule.resumeGame).toHaveBeenCalledTimes(1);
  expect(PlayModule.bootDiscImage).toHaveBeenCalledTimes(1);

  userEvent.click(button('Restart'));
  userEvent.click(button('Start over'));
  await waitFor(() => expect(PlayModule.bootDiscImage).toHaveBeenCalledTimes(2));
  await isRunning();
});

test('sends keys to the pad while a game runs', async () => {
  await setupReady();
  fireEvent.keyDown(document.body, { code: 'KeyZ' });
  expect(PlayModule.setPadInput).not.toHaveBeenCalled();

  openFile('game.iso');
  await isRunning();
  fireEvent.keyDown(document.body, { code: 'KeyZ' });
  expect(PlayModule.setPadInput).toHaveBeenLastCalledWith(PadButton.Cross, 0xFF);
  fireEvent.blur(window);
  expect(PlayModule.setPadInput).toHaveBeenLastCalledWith(PadButton.Cross, 0);

  // Enter on a button of the page presses that one.
  PlayModule.setPadInput.mockClear();
  fireEvent.keyDown(button('Saves'), { code: 'Enter' });
  expect(PlayModule.setPadInput).not.toHaveBeenCalled();
  // The other keys are still the game's.
  fireEvent.keyDown(button('Saves'), { code: 'KeyZ' });
  expect(PlayModule.setPadInput).toHaveBeenLastCalledWith(PadButton.Cross, 0xFF);
});

test('asks before another game replaces the one that runs', async () => {
  await setupGame();
  openFile('other.iso');
  expect(screen.getByRole('alertdialog')).toHaveTextContent('Open other.iso?');
  userEvent.click(button('Keep playing'));
  expect(PlayModule.bootDiscImage).toHaveBeenCalledTimes(1);
  expect(button('Pause')).toBeEnabled();

  openFile('other.iso');
  userEvent.click(button('Open it'));
  await waitFor(() => expect(PlayModule.bootDiscImage).toHaveBeenLastCalledWith('other.iso'));
  await isRunning();
});

test('keeps a paused game paused after a question', async () => {
  await setupGame();
  userEvent.click(button('Pause'));
  userEvent.click(button('Restart'));
  userEvent.click(button('Keep playing'));
  expect(PlayModule.resumeGame).not.toHaveBeenCalled();
});

test('leaves a game waiting behind the start page', async () => {
  await setupGame();
  userEvent.click(button('Start page'));
  expect(PlayModule.pauseGame).toHaveBeenCalled();
  expect(screen.getByText('Open another game')).toBeInTheDocument();
  PlayModule.setPadInput.mockClear();
  fireEvent.keyDown(document.body, { code: 'KeyZ' });
  expect(PlayModule.setPadInput).not.toHaveBeenCalled();

  userEvent.click(button('Continue'));
  expect(PlayModule.resumeGame).toHaveBeenCalled();
  expect(screen.getByRole('status')).not.toHaveClass('toast-shown');
  expect(button('Save')).toBeEnabled();

  // Opening another one from there shows it.
  userEvent.click(button('Start page'));
  openFile('other.iso');
  userEvent.click(button('Open it'));
  await isRunning();
  expect(PlayModule.bootDiscImage).toHaveBeenLastCalledWith('other.iso');
});

test('says that the emulator stopped', async () => {
  await setupGame();
  const crash = (watchForCrashes as jest.Mock).mock.calls.slice(-1)[0][0];
  act(() => crash());
  expect(screen.getByRole('alert')).toHaveTextContent("The emulator isn't running");
  expect(button('Reload the page')).toBeEnabled();
  expect(screen.queryByRole('button', { name: 'Continue' })).not.toBeInTheDocument();
});

test('goes on saying why it cannot run when a controller is connected', async () => {
  (initPlayModule as jest.Mock).mockImplementation(() => Promise.reject(new Error('No WebGL2.')));
  setupApp().dispatch(init());
  await screen.findByRole('alert');
  fireEvent(window, Object.assign(new Event('gamepadconnected'), { gamepad: { id: 'Pad' } }));
  expect(screen.getByRole('alert')).toHaveTextContent('No WebGL2.');
});

test('pauses a game that starts while the page is hidden', async () => {
  await setupReady();
  jest.spyOn(document, 'hidden', 'get').mockReturnValue(true);
  openFile('game.iso');
  await isRunning();
  await waitFor(() => expect(button('Resume')).toBeEnabled());
});

test('says how to turn on the sound that the browser stopped', async () => {
  (isSoundBlocked as jest.Mock).mockReturnValue(true);
  await setupGame();
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Click the game to turn its sound on.'), { timeout: 2500 });
});

test('lets go of the on-screen buttons that go away under a finger', async () => {
  // jsdom has neither.
  Object.assign(window, { PointerEvent: window.MouseEvent });
  HTMLElement.prototype.setPointerCapture = jest.fn();
  await setupGame();
  userEvent.click(button('Controls'));
  userEvent.selectOptions(screen.getByLabelText('Show on-screen buttons'), 'on');
  fireEvent.pointerDown(button('Cross'));
  expect(PlayModule.setPadInput).toHaveBeenLastCalledWith(PadButton.Cross, 0xFF);
  userEvent.selectOptions(screen.getByLabelText('Show on-screen buttons'), 'off');
  expect(PlayModule.setPadInput).toHaveBeenLastCalledWith(PadButton.Cross, 0);
});

test('changes a key and keeps it', async () => {
  await setupGame();
  userEvent.click(button('Controls'));
  userEvent.click(button('Cross: Z'));
  // Still held from choosing the button
  fireEvent.keyDown(document.body, { code: 'Enter', repeat: true });
  expect(button('Cross: press a key')).toBeInTheDocument();
  fireEvent.keyDown(document.body, { code: 'KeyP' });
  expect(button('Cross: P')).toBeInTheDocument();
  expect(JSON.parse(window.localStorage.getItem('play.preferences') || '').keys.cross).toBe('KeyP');

  // It isn't the shortcut for pausing any more.
  fireEvent.keyDown(document.body, { code: 'KeyP' });
  expect(PlayModule.setPadInput).toHaveBeenLastCalledWith(PadButton.Cross, 0xFF);
  expect(PlayModule.pauseGame).not.toHaveBeenCalled();

  userEvent.click(button('Back to the default keys'));
  expect(button('Cross: Z')).toBeInTheDocument();
});

test('shows buttons on the screen when asked to', async () => {
  await setupGame();
  expect(screen.queryByRole('group', { name: 'On-screen buttons' })).not.toBeInTheDocument();
  userEvent.click(button('Controls'));
  userEvent.selectOptions(screen.getByLabelText('Show on-screen buttons'), 'on');
  expect(screen.getByRole('group', { name: 'On-screen buttons' })).toBeInTheDocument();
});

test('saves and loads in the current slot', async () => {
  await setupGame();
  expect(button('Load')).toBeDisabled();
  userEvent.click(button('Save'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Saved in slot 1.'));
  await waitFor(() => expect(button('Load')).toBeEnabled());

  userEvent.click(button('Saves'));
  userEvent.click(screen.getByRole('radio', { name: /Slot 1(?!0)/ }));
  fireEvent.keyDown(screen.getByRole('radio', { name: /Slot 1(?!0)/ }), { key: 'ArrowDown' });
  expect(screen.getByRole('radio', { name: /Slot 3/ })).toHaveFocus();
  fireEvent.keyDown(screen.getByRole('radio', { name: /Slot 3/ }), { key: 'ArrowRight' });
  expect(screen.getByRole('radio', { name: /Slot 4/ })).toBeChecked();
  fireEvent.keyDown(document.body, { code: 'F2' });
  await waitFor(() => expect(PlayModule.saveStateSlot).toHaveBeenLastCalledWith(3));
  await waitFor(() => expect(button('Load')).toBeEnabled());
  fireEvent.keyDown(document.body, { code: 'F4' });
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Loaded slot 4.'));
  expect(PlayModule.loadStateSlot).toHaveBeenLastCalledWith(3);
});

test('downloads, opens and deletes a save', async () => {
  const { createObjectURL, revokeObjectURL } = URL;
  URL.createObjectURL = jest.fn(() => 'blob:save');
  URL.revokeObjectURL = jest.fn();
  // jsdom cannot follow the download link.
  const click = jest.spyOn(HTMLAnchorElement.prototype, 'click').mockImplementation(() => {});
  try {
    await setupGame();
    userEvent.click(button('Saves'));
    const actions = within(screen.getByRole('group', { name: 'Slot 1' }));
    expect(actions.getByText('Download')).toBeDisabled();
    userEvent.upload(screen.getByLabelText('Open a save'), zip('game.zip'));
    await waitFor(() => expect(actions.getByText('Download')).toBeEnabled());
    expect(PlayModule.importState).toHaveBeenCalledWith('/work/import.zip', 0);
    expect(PlayModule.FS.unlink).toHaveBeenCalledWith('/work/import.zip');

    userEvent.click(actions.getByText('Download'));
    await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Downloaded the save.'));
    expect(click).toHaveBeenCalled();

    userEvent.click(actions.getByText('Delete'));
    expect(PlayModule.deleteStateSlot).not.toHaveBeenCalled();
    userEvent.click(actions.getByText('Delete for good?'));
    await waitFor(() => expect(actions.getByText('Download')).toBeDisabled());
    expect(PlayModule.deleteStateSlot).toHaveBeenCalledWith(0);
  } finally {
    Object.assign(URL, { createObjectURL, revokeObjectURL });
  }
});

test('rejects a file that is not a save', async () => {
  await setupGame();
  userEvent.click(button('Saves'));
  userEvent.upload(screen.getByLabelText('Open a save'), new File([Uint8Array.from([1, 2, 3, 4])], 'notes.zip'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('That file is not a Play save.'));
  expect(PlayModule.importState).not.toHaveBeenCalled();
});

test('says what went wrong with a save and goes on', async () => {
  PlayModule.saveStateSlot = jest.fn(() => answer(SAVE, 0, 'Could not save.'));
  PlayModule.importState = jest.fn(() => answer(IMPORT, 0, 'Could not load.'));
  await setupGame();
  userEvent.click(button('Save'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Could not save.'));
  userEvent.click(button('Saves'));
  userEvent.upload(screen.getByLabelText('Open a save'), zip('bad.zip'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Could not load.'));
  expect(button('Save')).toBeEnabled();
  expect(button('Load')).toBeDisabled();
});

const addToCard = (name: string) => userEvent.upload(screen.getByLabelText('Add a save to memory card 1'), new File(['x'], name));

test('shows what is on the memory cards', async () => {
  onCards = [
    // "Ｇａｍｅ　２", as games write it: wide letters in Shift-JIS
    { card: 0, id: text('BASLUS-2'), title: '8266828182 8d828581408251'.replace(' ', ''), size: 1024 },
    { card: 0, id: text('NOTITLE'), title: '', size: 1 },
    { card: 1, id: text('BASLUS-3'), title: text('Two\nlines'), size: 2000000 },
  ];
  await setupReady();
  const first = await screen.findByRole('region', { name: 'Memory card 1' });
  expect(await within(first).findByText('Game 2')).toBeInTheDocument();
  expect(within(first).getByText('BASLUS-2, 1 KB')).toBeInTheDocument();
  expect(within(first).getByText('NOTITLE')).toBeInTheDocument();
  const second = screen.getByRole('region', { name: 'Memory card 2' });
  expect(within(second).getByText('Two lines')).toBeInTheDocument();
  expect(within(second).getByText(/BASLUS-3, 1.954 KB/)).toBeInTheDocument();
});

test('adds a save to the memory card, and only replaces one when asked to', async () => {
  await setupReady();
  expect(await screen.findByText('Nothing on it yet.')).toBeInTheDocument();
  expect(screen.queryByRole('region', { name: 'Memory card 2' })).not.toBeInTheDocument();
  addToCard('first.max');
  expect(await screen.findByText('First Game')).toBeInTheDocument();
  expect(PlayModule.importCardSaves).toHaveBeenLastCalledWith('/work/import.card', 0, 0);
  expect(PlayModule.FS.unlink).toHaveBeenCalledWith('/work/import.card');

  addToCard('first.max');
  expect(await screen.findByRole('alertdialog')).toHaveTextContent('Replace First Game?');
  userEvent.click(button('Keep it'));
  expect(PlayModule.importCardSaves).toHaveBeenCalledTimes(2);
  addToCard('first.max');
  userEvent.click(await screen.findByRole('button', { name: 'Replace it' }));
  await waitFor(() => expect(PlayModule.importCardSaves).toHaveBeenLastCalledWith('/work/import.card', 0, 1));
  // There was no game to pause or go on with.
  expect(PlayModule.pauseGame).not.toHaveBeenCalled();
  expect(PlayModule.resumeGame).not.toHaveBeenCalled();
});

test('says why a save cannot be added', async () => {
  PlayModule.importCardSaves = jest.fn(() => answer(CARD_IMPORT, 0, 'Unknown input file format.'));
  await setupReady();
  addToCard('bad.psu');
  expect(await screen.findByRole('alert')).toHaveTextContent('Could not add bad.psu. Unknown input file format.');
  expect(screen.getByLabelText('Add a save to memory card 1')).toBeEnabled();
});

test('downloads and deletes a save on the memory card during a game', async () => {
  onCards = [{ card: 0, id: text('BASLUS-1'), title: text('First Game'), size: 5000 }];
  URL.createObjectURL = jest.fn(() => 'blob:save');
  URL.revokeObjectURL = jest.fn();
  let downloaded = '';
  jest.spyOn(HTMLAnchorElement.prototype, 'click').mockImplementation(function(this: HTMLAnchorElement) {
    downloaded = this.download;
  });
  await setupGame();
  userEvent.click(button('Saves'));
  userEvent.click(screen.getByRole('tab', { name: 'Memory cards' }));
  userEvent.click(await screen.findByRole('button', { name: 'Download First Game' }));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Downloaded First Game.'));
  expect(PlayModule.exportCardSave).toHaveBeenCalledWith(0, text('BASLUS-1'));
  expect(downloaded).toBe('BASLUS-1.psu');

  userEvent.click(button('Delete First Game'));
  expect(PlayModule.deleteCardSave).not.toHaveBeenCalled();
  userEvent.click(button('Delete First Game for good?'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Deleted First Game from memory card 1.'));
  expect(screen.getByText('Nothing on it yet.')).toBeInTheDocument();
});

test('adds a dropped save to the memory card, and the game goes on after the question', async () => {
  onCards = [{ card: 0, id: text('BASLUS-1'), title: text('First Game'), size: 5000 }];
  await setupGame();
  fireEvent.drop(document.body, { dataTransfer: { files: [new File(['x'], 'first.PSU')] } });
  expect(await screen.findByRole('alertdialog')).toBeInTheDocument();
  expect(PlayModule.pauseGame).toHaveBeenCalledTimes(1);
  userEvent.click(button('Replace it'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Added First Game to memory card 1.'));
  expect(PlayModule.resumeGame).toHaveBeenCalledTimes(1);
  expect(PlayModule.bootDiscImage).toHaveBeenCalledTimes(1);
});

test('does not load a save from another version', async () => {
  stored = [0];
  PlayModule.queryStateSlots = jest.fn(() => answer(QUERY, 1, slots('Made by a newer version')));
  await setupGame();
  userEvent.click(button('Saves'));
  expect(screen.getByText('Made by a newer version')).toBeInTheDocument();
  expect(button('Load')).toBeDisabled();
});

test('says when the browser will not keep a save', async () => {
  (initPlayModule as jest.Mock).mockImplementation(() => Promise.resolve(false));
  await setupGame();
  userEvent.click(button('Save'));
  await waitFor(() => expect(screen.getByRole('status')).toHaveTextContent('Saved until this page closes.'));
});

test('shows the settings that matter here and changes them', async () => {
  await setupGame();
  userEvent.click(button('Settings'));
  expect(screen.getByLabelText('Cap frame rate')).toBeChecked();
  expect(screen.queryByText('Vulkan only')).not.toBeInTheDocument();
  expect(screen.queryByText('Arcade')).not.toBeInTheDocument();
  expect(button('Back to the defaults')).toBeDisabled();

  userEvent.selectOptions(screen.getByLabelText('Resolution'), '2');
  expect(PlayModule.setSetting).toHaveBeenLastCalledWith('renderer.opengl.resfactor', 2);
  userEvent.click(button('Back to the defaults'));
  expect(PlayModule.setSetting).toHaveBeenLastCalledWith('renderer.opengl.resfactor', 1);

  fireEvent.keyDown(document.body, { code: 'Escape' });
  expect(screen.queryByLabelText('Resolution')).not.toBeInTheDocument();
});

test('changes the volume and keeps it', async () => {
  await setupGame();
  expect(PlayModule.soundOutput.setVolume).toHaveBeenLastCalledWith(1);
  fireEvent.change(screen.getByLabelText('Volume'), { target: { value: '50' } });
  expect(PlayModule.soundOutput.setVolume).toHaveBeenLastCalledWith(0.25);
  userEvent.click(button('Turn the sound off'));
  await waitFor(() => expect(PlayModule.soundOutput.setVolume).toHaveBeenLastCalledWith(0));
  expect(JSON.parse(window.localStorage.getItem('play.preferences') || '')).toMatchObject({ volume: 0.5, muted: true });
});

test('shows the speed', async () => {
  await setupGame();
  jest.useFakeTimers();
  try {
    userEvent.click(button('Pause'));
    expect(screen.getByTitle('Pictures per second')).toHaveTextContent('– f/s');
  } finally {
    jest.useRealTimers();
  }
  act(() => PlayModule.onRunningStateChange(1));
  await waitFor(() => expect(screen.getByTitle('Pictures per second')).toHaveTextContent('60 f/s'), { timeout: 2500 });
});

test('offers a new version, but not during a game', async () => {
  const store = await setupGame();
  act(() => { store.dispatch(newVersionFound()); });
  userEvent.click(button('Start page'));
  expect(button('Continue')).toBeInTheDocument();
  expect(screen.queryByRole('button', { name: 'Use it now' })).not.toBeInTheDocument();
});

test('says when another tab is in the way of a new version', async () => {
  const store = setupApp();
  await act(async () => { await store.dispatch(init()); });
  expect(screen.queryByRole('button', { name: 'Use it now' })).not.toBeInTheDocument();
  act(() => { store.dispatch(newVersionFound()); });
  (startNewVersion as jest.Mock).mockResolvedValue(false);
  userEvent.click(button('Use it now'));
  await waitFor(() => expect(screen.getByRole('alert')).toHaveTextContent('another tab or window'));
});

test('offers to install itself while the browser can', async () => {
  const store = setupApp();
  await act(async () => { await store.dispatch(init()); });
  expect(screen.queryByRole('button', { name: 'Install' })).not.toBeInTheDocument();
  act(() => { store.dispatch(installPossible(true)); });
  (install as jest.Mock).mockImplementation((onChange) => onChange(false));
  userEvent.click(button('Install'));
  expect(install).toHaveBeenCalledTimes(1);
  expect(screen.queryByRole('button', { name: 'Install' })).not.toBeInTheDocument();
});
