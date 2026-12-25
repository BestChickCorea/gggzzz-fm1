# Changelog

What changed in the firmware. The releases have their own notes.

## 0.27.1 (not released yet)

- Fixed: a wait could end at once instead of after its time. A time stamped a millisecond after the frame read its clock (by a key or
  a knob in the same frame, or by `| 1u`, which keeps 0 for "none") made the unsigned subtraction wrap to 49 days. Six checks compare
  signed now:
  - a scene's key in SAVE, which is held 0.7 s to write over the scene: a tap could have done it
  - PANIC sent from a computer, which stays down for 1.2 s
  - the 60 ms the sound ducks for before a save
  - the 1.5 s before changed settings are written
  - the big value of the knob being turned
  - the progression, held on the step being edited

  The same slip was found on an FM-1 in OhmBlobs, in its check for a computer that has gone. Hivegrind FM1 has no such check: a computer
  can't hold its buttons or keys. No control, message or saved format changed. `app/tests/timers.txt` tests it.
