# The app's 3D simulator

- `polar-parser.js`, `material.js`, `material-wrap.js`, `simulator.js`: unchanged copies from
  https://github.com/Marioskiv/polar-cnc-converter 2.29.0 (MIT, the same author). Change them there, then copy.
- `three.min.js`, `OrbitControls.js`: three.js (MIT, `LICENSE-three.txt`).
- `sim.html`, `h4sim.js`, `track.js`: this project (GPL-3.0-or-later): the page, work in small pieces so that STOP
  is never held up, and the comparison of the H4's position with the program.
- The view (`operatorView` in `h4sim.js`): as the operator stands at the lathe: chuck left, X+ towards the operator,
  Z+ right, 45 degrees between them. C+ turns the chuck clockwise seen from the cutter (the near side goes up).
- `air-test.ngc`: a test program for a run in the air (made with the converter from `air-test-cam.nc`).
