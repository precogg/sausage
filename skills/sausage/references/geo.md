# Meshes and Layouts by Code: packages/geo

Pure Ring 0 code: it needs no service, so it runs in a test or on a worker too.

  let part = geo.MeshBuilder.new()
  part.add_cylinder(0.3, 0.2, 2.0)?              // radius below, above, height; also sphere, capsule, prism, lathe, tube, polygon
  part.add_box(core.V3 {}, core.V3.new(1.0, 2.0, 1.0))?   // middle, size; `blood show --sig geo.MeshBuilder.add_box` has the rest
  part.set_palette_swatch(3, 4, 2)?              // one color of a 4 by 2 palette
  part.translate(core.V3.new(4.0, 0.0, 0.0))?
  whole.merge(part)
  let mesh = platform.Render.load_mesh(whole.to_gsm2()?.view_of())

to_gsm2 is what a .mesh file has. For a mesh that a scene names, have a tool of yours (`sausage guide commands`) write it: std.sys.Fs.write_atomic("assets/crate.mesh", part.to_gsm2()?.view_of())?.

- Operations work on all that is in a builder: make each part in its own, then merge it.
- set_group(.Bare) is for glass: no outline and no shadow.
- geo.Path2D is a path of lines and arcs: sample_at, offset, part. sweep_along pulls an outline along it: walls, curbs, rails.
- geo.IntervalSet1D cuts openings from a path and packs things between them.
- geo.scatter_poisson spreads points; geo.Placement says why something has no room. Both draw with debug_lines.
- root.fork_str("trees") gives each part of a generator dice of its own.
- extrude_rings and fill_rings take shapes with holes, such as the letters of a font: what the rings go around is filled, as in TrueType, so holes turn the other way, and rings may overlap and cross themselves. A solid of overlapping loops is closed, with no walls inside; a shape thinner than a millionth of its size is refused with geo.too_thin.
- set_glow and write_glow make vertices glow, 0 to 1 of their color (ADR 0065). set_shape("Smile", moves)? gives the builder a shape key, a geo.ShapeMove of position and normal for each vertex; every operation takes keys along, and compute_normals works out anew how they turn the normals; shaped(weights)? bakes them into a mesh of its own. At most 64 keys, and weights from -1000 to 1000.
- stats() tells sizes, counts and open edges (0 for a closed solid).
