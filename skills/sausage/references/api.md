# Look Up a Function or a Type

The guide shows the way. What a function takes and what a type has, Blood says, in the project's folder:

  blood show --sig --docs geo.MeshBuilder.add_box     What it takes, with defaults, what it needs and how it fails
  blood show scene.ResolvedEntry                      All fields of a type, with their defaults and what they are for
  blood map .sausage/packages/geo --kind fn --sig     All functions of a package; --kind type --names for its types
  blood guide std                                     The standard library, and `blood guide traps` what goes wrong first

- The engine's packages are in .sausage/packages, as many as your package.blood files name. A package that is missing there needs a Dep: Dep { name: "geo", source: .Path { path: "../.sausage/packages/geo" } }, and `sausage sync`.
- Most of the engine fails with core.Diagnostic. The standard library has errors of its own, such as std.json.Bad: catch them where they happen.
- A service that a function `needs` has to be in the `needs` of yours too, up to on_reload or tick. Which these may have is in `sausage guide spine`; draw has only platform.Render.
