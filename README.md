# Voice to MIDI (Audio Unit)

Sing or hum into a mic and get MIDI notes, snapped to the key and scale you pick. Built for Logic Pro.

- Put **Voice to MIDI** on the audio track your mic comes in on (Audio FX > Audio Units > HC Audio) and turn on input monitoring.
- It sends notes out of a virtual MIDI port named **Voice to MIDI**. Logic treats that like a keyboard, so the selected software instrument track plays and records them.
- 25 scales in any key, octave shift, mic sensitivity, response time, velocity, re-trigger for repeated notes.

Builds run on GitHub Actions (see the Actions tab). Each build produces a zip with the plugin and a double-click installer.

Built with [JUCE](https://juce.com) (AGPLv3).
