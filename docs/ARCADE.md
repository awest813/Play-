# Namco System 2x6 arcade games

## Placing dongle images and disc images

The files required to run arcade games should be placed inside the `arcaderoms` subdirectory of your `Play Data Files` directory.

```
arcaderoms/
  bldyr3b.zip
  bldyr3b/
    bldyr3b.chd
  tekken4.zip
  tekken4/
    tef1dvd0.chd
```

## Controls

Some arcade specific actions are mapped to these buttons on the PS2 controller mappings:

- Service/Coin: SELECT
- Test: L3 & R3 pressed at the same time

### Light Gun Support

For games that support light guns, the following buttons are mapped:

- Gun Trigger: CIRCLE
- Pedal: TRIANGLE

The mouse's cursor position on the emulator's window will be used for the gun's position. It's also possible to map mouse buttons to CIRCLE or TRIANGLE in controller settings for a better experience.

**Note for Time Crisis 3**: This game requires prior calibration of the light gun in service menu. Hold the Test buttons, go in "I/O Test" then "Gun Initialize" and press the Pedal button to calibrate the gun (shoot at the center). This only needs to be done once.

### Taiko Drum Support

For Taiko no Tatsujin games, the following buttons are mapped:

- Left Men (面) : L1
- Left Fuchi (ふち) : L2
- Right Men (面) : R1
- Right Fuchi (ふち) : R2

### Driving Support

For driving games, the following buttons are mapped:

- Wheel : Left Analog Stick X +/-
- Gas Pedal : Left Analog Stick Y +
- Brake Pedal : Right Analog Stick X +

## Troubleshooting

### Failed to open CHD file

There are a lot of dumps out there that are not in the proper format, especially for games using CDs or DVDs. The emulator expects CDVD images
to be compressed using chdman's `createcd` or `createdvd` command. If they are not, you will get an error. To check if a game uses CDVD or HDD
images, look inside the associated `arcadedef` file for `cdvd` or `hdd` settings.

It's possible to use `chdman` to verify whether your CDVD image is really a CDVD image. Use this command on your image:

```
chdman info -i image.chd
```

If you see `CHT2` metadata in the output, it means your image is a CDVD image.
If you see `GDDD` metadata in the output, it means your image is a HDD image and that it needs to be converted to CDVD.

Conversion from HDD to CDVD can be done this way:

```
mv image.chd image.chd.orig
chdman extracthd -i image.chd.orig -o image.iso
chdman createcd -i image.iso -o image.chd
```
