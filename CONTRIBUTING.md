# Contributing to Lacuna

Bug reports, ideas and pull requests are all welcome.

**Reporting a bug:** say what you did, what happened instead, and your distribution, desktop and GTK version. If a story went
wrong in a way it shouldn't, save the take with Ctrl+S and attach it. A take holds the story and your keys, and nothing else.

**Sending a change:**

1. For anything large, open an issue first so we can agree on the approach.
2. Fork the repository, make your change, and keep the pull request to one thing.
3. Build without warnings and run `ctest --test-dir build`. For anything that touches memory, build with `-DLACUNA_SANITIZE=ON` too.
4. Say what you tested, and on which desktop. `tools/uiplay/headless.sh` runs the app in a hidden session, if you have sway.

Changes to how hard a key pushes need numbers. `tools/probe.cpp` makes them.

The code is available to read and improve here, but not to reuse elsewhere. By contributing, you agree to section 4 of the
[licence](LICENSE): you keep the copyright in your work and let Lacuna use it.
