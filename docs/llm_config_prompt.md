# RGB MIC — AI Config Prompt & JSON Format

Copy the prompt below into ChatGPT, Claude, or Gemini, add what you want your buttons and lights to do at the end, then paste the JSON output into **2. Import / Export & AI Prompt** on `http://192.168.7.1` (or save it as a `.json` file and click **Load .json file**).

## Copy-Paste Prompt

```text
You are generating a JSON configuration for my RGB MIC macropad (4 vertical Choc switches: Switch 1 at bottom closest to USB-C up to Switch 4 at top closest to the microphone, plus a top Microphone LED).

Output ONLY valid JSON matching this exact schema (no markdown fences or explanation):
{
  "brightness": 50,
  "mic": {
    "trigger": "auto|press|mic_live|wispr|setup|always|off",
    "effect": "solid|blink|flash2|breathe",
    "color": "warm_white|white|cool_white|amber|red|orange|yellow|pink|green|cyan|blue|purple|#RRGGBB",
    "color2": "..."
  },
  "switches": [
    {
      "id": 1,
      "action": "mic_toggle|mic_wispr|wispr|ptt|setup|macro|off",
      "macro": "DOWN:CTRL TAP:V UP:CTRL",
      "trigger": "auto|press|mic_live|wispr|setup|always|off",
      "effect": "solid|blink|flash2|breathe",
      "color": "warm_white|white|cool_white|amber|red|orange|yellow|pink|green|cyan|blue|purple|#RRGGBB",
      "color2": "..."
    },
    { "id": 2, ... },
    { "id": 3, ... },
    { "id": 4, ... }
  ]
}

Macro tokens (when action is "macro"):
  TAP:KEY, DOWN:KEY, UP:KEY, WAIT:ms
  Supported keys: CTRL, SHIFT, ALT, WIN, A-Z, 0-9, F1-F24, ENTER, SPACE, TAB, ESC, BACKSPACE, DELETE, UP, DOWN, LEFT, RIGHT, HOME, END, PGUP, PGDN, MUTE, VOLUP, VOLDOWN.

Note: "flash2" alternates between "color" and "color2". "brightness" is 0-100.

Here is what I want my buttons and lights to do:
- Button 1 (closest to USB): toggle mic (hold for Wispr), flash red and green when I push it
- Button 2: toggle Wispr, light up red when the microphone is active
- Button 3: paste (Ctrl+V), purple when pressed
- Button 4 (closest to mic): toggle Setup mode, blue in setup mode
- Top mic LED: blink red when mic is live, warm white otherwise
```

## Example Output JSON

```json
{
  "brightness": 50,
  "mic": {
    "trigger": "mic_live",
    "effect": "blink",
    "color": "red",
    "color2": "warm_white"
  },
  "switches": [
    {
      "id": 1,
      "action": "mic_wispr",
      "macro": "",
      "trigger": "press",
      "effect": "flash2",
      "color": "red",
      "color2": "green"
    },
    {
      "id": 2,
      "action": "wispr",
      "macro": "",
      "trigger": "mic_live",
      "effect": "solid",
      "color": "red"
    },
    {
      "id": 3,
      "action": "macro",
      "macro": "DOWN:CTRL TAP:V UP:CTRL",
      "trigger": "press",
      "effect": "solid",
      "color": "purple"
    },
    {
      "id": 4,
      "action": "setup",
      "macro": "",
      "trigger": "setup",
      "effect": "solid",
      "color": "blue"
    }
  ]
}
```
