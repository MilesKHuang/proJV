# scripts/

One command, for a person: configure, build, run the tests, pack a release.

```bat
scripts\clean_and_build.bat          :: Windows -- loads the VS environment itself
```

```bash
./scripts/clean_and_build.sh        # Linux
```

Nothing here asks you to check yourself against a rule. The gates this repository keeps are the
tests (`ctest`) and the behaviour baselines (`python tests/baseline/run.py --check`); both run in
CI, and neither costs a consumer anything.
