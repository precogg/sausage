# Standardized World & Dual-Parity Scenes

- Handle<T>: 64-bit generational handle (index + gen), Copy + Eq.
- Pool<T>: generational SlotMap with O(1) ops and dense contiguous iteration.
- SparseMap<K, V>: opt-in sparse attachments honoring handle generations.
- TransformGraph: flat depth-sorted parent/child propagation with zero steady-state allocations.
- Blueprints & Scenes: canonical .bp.toml / .scene.toml with lossless Blood code DSL parity. See `sausage guide scenes`.
