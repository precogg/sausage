# Your Own Tools: sausage x

A sweep of the rules over a hundred runs, a view of every model, a check of all levels: write it in Blood, as a package in dev/, and name it in sausage.toml:

  [dev.commands]
  levels = "dev/levels"

dev/levels needs a package.blood with entry: "levels.main", and a place among `members` in workspace.blood. Then:

  sausage x                              Which commands there are; with --json as an array
  sausage x levels a b --strict          Builds it if something changed, and runs it with these arguments
  sausage x --release levels             Optimized, for long runs
  sausage x --no-cook levels             Without cooking assets/ first, for tools that read none

- Options for sausage stand before the name. All after it is the tool's, as it is; a -- right after the name is left out.
- --json reaches the tool from either side. Then print one JSON document to stdout and nothing else.
- The exit code is the tool's own: 0 all is well, 1 it found something, 2 its arguments are wrong. A trap is 101. When the tool does not build, it is 1, and 2 when sausage.toml is wrong. Ctrl-C goes to the tool, and sausage waits until it has ended.
- It runs in the project's folder. SAUSAGE_PROJECT_DIR, SAUSAGE_ASSETS_DIR (the cooked files) and SAUSAGE_ENGINE_DIR are whole paths: assets.Session.open_folder(std.sys.Env.var_non_empty("SAUSAGE_ASSETS_DIR") ?? ".sausage/assets").
- A tool may use what never ships, such as jolt, sdl3 and gpu.Probe, and may read a take: see observe.TimelineIndex in `sausage guide dvr`.
- Names have a to z, 0 to 9, - and _, and are not those of sausage's own verbs. Test the tool's functions in its own src/*_tests.blood; `sausage test` runs them.
