# One look on every screen

🇫🇮 [Suomeksi](DESIGN.fi.md)

OpenHolter 0.8.0 has a new design system. The same recording is followed on very different screens: in a desktop window, in a phone's
browser and on a 1.75-inch round display. They now share their colours, type, motion and wording, so what you learn on one works on the others.

![Live view on the desktop](screenshots/en/live.png)

![The round recorder: Live, symptom mark and night theme](../device/docs/device.png)

*All pictures use the simulator, not real patient data.*

## Principles

1. **One thing at a time.** Each view has one main item. Batteries and gaps show up when something is wrong with them.
2. **A fill is a measurement, a mark is a finding.** A tile's colour tells which quantity it is, never whether the result is good.
   Extra beats, symptoms and signal quality are small marks with a letter, an icon or a word.
3. **A colour always means the same thing.** Colour is never the only sign.
4. **The ECG is neutral:** white on dark, near-black on light. Never green or red.
5. **Motion answers you or your body.** A button answers a press, the heart icon beats with the heart.
6. **Readable first.** The generator stops if a text colour has less contrast than WCAG AA asks for (4.5 : 1).

| Colour | Meaning |
|---|---|
| Blue | heart rate |
| Violet | heart rate variability |
| Teal | breathing |
| Copper | position |
| Grey | the recording itself |
| Red | recording, stopping, deleting, VES and poor signal |
| Yellow | SVES and warnings |
| Magenta | symptoms |
| Green | good signal |

## One source, several surfaces

The colours, sizes and durations are in one file, [`design/tokens.json`](../design/tokens.json). A small script turns it into the form each surface needs:

| Surface | Gets | How it adapts |
|---|---|---|
| Desktop app and browser | `openholter/static/tokens.css` | dark, light and eye-saver themes, three tile styles, backgrounds |
| [Round recorder](../device/README.md) | `device/ui/oh_tokens.h` | pure black background for the AMOLED screen, large type, sun and night themes |
| iPhone recorder (coming) | the same tokens | |

```bash
python3 design/generate.py           # write both files
python3 design/generate.py --check   # only check that they are up to date
```

## Same idea, different screen

- **Marking a symptom** works the same way everywhere: one press marks it, and for five seconds you can take it back.
  On the desktop a line under the button shows the time left. On the round screen it is a ring around the rim.
- **Stopping** always asks first, so a recording does not end by accident.
- **Round corners of the screen:** on the recorder every text stays inside the glass, and nothing is smaller than 20 pixels.
- **Dark by design:** AMOLED pixels are off when black. While recording, the resting screen shows only a dim dot and the duration, and they
  move slowly so that no pixel stays lit all the time.
- **The same words** are used for the same things on every surface.

## Parts by others

The typeface is [Montserrat](https://github.com/JulietaUla/Montserrat) (SIL Open Font License) and the app's icons are from
[Lucide](https://lucide.dev) (ISC). The licences are next to the files in `openholter/static/`.
