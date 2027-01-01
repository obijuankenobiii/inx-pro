# Quick theme switcher checks

Run `python3 test/quick_themes/run.py` for the production hold detector and
screen geometry checks under AddressSanitizer and UndefinedBehaviorSanitizer.

Build with `pio run -e simulator`, then run
`python3 test/quick_themes/simulator.py`. This uses real Home touch input and
saved theme files to check the configured Home hold, cached preview browsing,
activation persistence, Customize, Add, cancelling Add, saving a new theme,
the circular close button, and preservation of shorter widget holds. Saved
previews use the Home renderer and are cached while browsing. Screenshots and logs are written to
`/tmp/inx-quick-themes`.

The live-hold scenario keeps the finger down for five seconds and verifies that
the switcher opens at the configured threshold. Its first paint uses the existing Home frame;
missing neighbors load afterward. A second opening verifies that neighbor
previews survive closing the picker and are reused.

The trash scenario deletes an inactive and an active theme, checks the remaining
selection and cached cards, protects the last theme, and verifies persistence
after restarting the simulator.
Run `python3 test/quick_themes/simulator.py --delete-only` to check that flow alone.
