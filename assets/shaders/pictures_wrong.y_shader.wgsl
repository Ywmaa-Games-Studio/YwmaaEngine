// For the picture tests: it doesn't work, so its materials are drawn like the default one. The log names line 5.

struct material_values { tint: vec4f }

fn fragment(in: surface_input, m: material_values, s: ptr<function, surface>) { (*s).albedo = m.tint; }
