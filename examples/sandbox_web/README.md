# Browser sandbox

Run `bun tools/web_proof.ts` from the repository root on Linux with the NVIDIA Vulkan driver, Chrome for Testing, Firefox and Xvfb. Set `CHROME` or `BLOOD_WASM_LD` to override the executables. The proof builds the native cooker in a separate workspace under `build/web_cook` so that Blood never passes the sandbox's WASM linker flags to the native linker.

Serve `build/web` on localhost or HTTPS and open the page without a query string to play. Use WASD or the left stick to push the cube. Space, the bottom gamepad button or a click lifts it. Click to capture the mouse, move it horizontally to push, and press Escape to release it. M changes material, R reloads the surface and Q toggles 4× MSAA. Inspect `window.sausage.stats()` in the console.

The acceptance page runs only with `?proof=` and its loopback token. It injects a missing vertex entry point into a single pipeline and delays the scoped validation result while the preceding configuration keeps drawing. It separately creates a buffer with invalid usage to exercise uncaptured errors. Both browsers must report exactly one such error.

The 1280×720 proof measures payload sizes and memory. Frame time in the stats is the duration of the latest step. It is not an integrated-GPU laptop FPS measurement.
