#!/usr/bin/env bun
/**
 * Fuzz the decoder with libFuzzer, under the sanitizers for addresses and undefined behaviour:
 *
 *     bun packages/voice_native/tests/fuzz.ts [--seconds 30] [--keep DIR]
 *
 * libopus is built once more for it, with the sanitizers in it too, as the archive that ships has none. DIR keeps what was
 * found from one run to the next. Not on Windows, where Clang has no such build of libFuzzer for this C runtime.
 */
import { existsSync, mkdirSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { parseArgs } from "node:util";
import { ROOT, WINDOWS, capture, fail, run } from "../../../tools/lib/run";
import { PINS, verifiedSource } from "../../../tools/lib/sources";
import { CC, compile, scratch } from "./build";

if (WINDOWS) fail("fuzz.ts runs on Linux and macOS", 2);
const { values } = parseArgs({ options: { seconds: { type: "string", default: "30" }, keep: { type: "string" } } });
const seconds = Number(values.seconds);
if (!Number.isInteger(seconds) || seconds < 1) fail("--seconds takes a whole number of at least 1", 2);

const CHECKS = "-fsanitize=address,undefined";
// Named after the commit, so that another pin is another build.
const build = join(ROOT, "vendor/build", `opus-fuzz-${PINS.opus[1].slice(0, 12)}`);
const library = join(build, "libopus.a");
if (!existsSync(library)) {
  const flags = `${CHECKS} -fsanitize=fuzzer-no-link -fno-omit-frame-pointer -g`;
  run(["cmake", "-S", verifiedSource("opus"), "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", `-DCMAKE_C_COMPILER=${CC}`, `-DCMAKE_C_FLAGS=${flags}`,
    "-DOPUS_FORTIFY_SOURCE=OFF", "-DOPUS_DRED=OFF", "-DOPUS_OSCE=OFF", "-DOPUS_ENABLE_FLOAT_API=ON", "-DOPUS_HARDENING=ON"]);
  run(["cmake", "--build", build, "--parallel"]);
}

const dir = scratch("voice-fuzz");
const exe = join(dir, "fuzz");
// libFuzzer is C++, whose library Clang alone does not always find.
const stdcpp = process.platform === "linux" ? capture(["g++", "-print-file-name=libstdc++.so"]) : undefined;
compile(exe, ["tests/fuzz.c", "csrc/opus_shim.c"], [CHECKS, "-fno-sanitize-recover=undefined", "-fsanitize=fuzzer", ...(stdcpp ? [`-L${dirname(stdcpp)}`] : [])], library);
const corpus = values.keep ? resolve(values.keep) : join(dir, "corpus");
mkdirSync(corpus, { recursive: true });
run([exe, `-max_total_time=${seconds}`, "-max_len=8192", "-timeout=10", "-rss_limit_mb=2048", "-print_final_stats=1", `-artifact_prefix=${ROOT}/build/voice-fuzz-`, corpus], { cwd: dir });
