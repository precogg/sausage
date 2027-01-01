// One host per WebAssembly instance. Bind instance.exports before calling constructors.
const NONE = 0xffffffff
let nextEpoch = 0

export async function createStepHost({ gpu = navigator.gpu, adapterOptions = { powerPreference: 'high-performance' }, deviceDescriptor = {} } = {}) {
  const adapter = await gpu?.requestAdapter(adapterOptions)
  if (!adapter) throw Error('WebGPU adapter unavailable')
  const requiredLimits = {}
  for (const name in adapter.limits) if (typeof adapter.limits[name] === 'number') requiredLimits[name] = adapter.limits[name]
  const device = await adapter.requestDevice({ requiredLimits, ...deviceDescriptor })
  return new Host(gpu, adapter, device)
}

class Host {
  epoch = ++nextEpoch
  tickets = new Map()
  captures = new Map()
  errors = []
  droppedErrors = 0
  lost = false
  frame = 0
  retired = []
  batches = new Set()
  submitted = Promise.resolve()

  constructor(gpu, adapter, device) {
    this.gpu = gpu
    this.adapter = adapter
    this.device = device
    const epoch = this.epoch
    device.addEventListener('uncapturederror', event => {
      if (epoch === this.epoch) this.report('uncaptured', 'gpu.uncaptured', event.error)
    })
    device.lost.then(info => {
      for (const batch of this.batches) this.destroy(batch)
      this.lost = true
      this.clearCaptures()
      if (epoch !== this.epoch) return
      this.report('device', 'gpu.device_lost', info)
    })
  }

  report(label, code, error, pipeline = 0, frame = this.frame) {
    if (this.errors.length >= 64) { this.droppedErrors++; return }
    this.errors.push({ label, code, message: error.message || String(error), pipeline, frame })
  }

  destroy(batch) {
    if (!this.batches.delete(batch)) return
    for (const x of batch) x.destroy()
  }

  // Batch objects, never handles. A later submission in this same step may still use them.
  retire(object) {
    if (!this.retired.length) queueMicrotask(() => {
      const batch = this.retired
      this.retired = []
      this.batches.add(batch)
      if (this.lost) this.destroy(batch)
      else this.submitted.then(() => this.destroy(batch))
    })
    this.retired.push(object)
  }

  close() {
    if (!this.epoch) return
    this.epoch = 0
    this.tickets.clear()
    this.clearCaptures()
    this.retire(this.device)
    this.program = undefined
    this.things.length = 1
  }

  clearCaptures() {
    for (const r of this.captures.values()) r.buffer.destroy()
    this.captures.clear()
  }

  capture(slot, generation) {
    const r = this.captures.get(slot)
    if (r && r.epoch === this.epoch && r.generation === generation) return r
  }

  finishCapture(slot, r) {
    if (this.captures.get(slot) !== r) return
    this.captures.delete(slot)
    if (r.buffer.mapState === 'mapped') r.buffer.unmap()
    r.buffer.destroy()
  }

  endValidation(raw) {
    const epoch = this.epoch, frame = this.frame
    const ticket = { state: 0 }
    if (raw) this.tickets.set(raw, ticket)
    // Pop both before the next pipeline starts, then await both results off the WASM stack.
    Promise.allSettled([this.device.popErrorScope(), this.device.popErrorScope()]).then(results => {
      if (this.epoch !== epoch || !raw || this.tickets.get(raw) !== ticket) return
      for (const result of results) {
        if (result.status === 'rejected') {
          const error = result.reason ?? Error('WebGPU error scope failed')
          this.report('popErrorScope', 'gpu.validation', error, raw, frame)
          ticket.message = error.message || String(error)
        } else if (result.value) ticket.message = result.value.message || String(result.value)
      }
      ticket.state = ticket.message ? 2 : 1
    })
  }

  drop(id) {
    const x = this.things[id]
    if (!x) return
    if (x.isFrame) x.isFrame.frame = 0
    else if (x.context && x.frame) this.drop(x.frame)
    else if (x.destroy && x !== this.device) this.retire(x)
    this.things[id] = null
    this.free.push(id)
  }
  program
  /** What the program knows by a number. 0 is nothing. */
  things = [null]
  free = []

  keep(x) {
    const id = this.free.pop() ?? this.things.length
    this.things[id] = x
    return id
  }
  // Views of the memory are made each time, because growing it makes the old ones useless.
  bytes(at, n) { return new Uint8Array(this.program.memory.buffer, at >>> 0, n >>> 0) }
  text(at, n) { return new TextDecoder().decode(this.bytes(at, n)) }
  json(at, n) { return JSON.parse(this.text(at, n), (_, v) => (v !== null && typeof v === 'object' && '$' in v ? this.things[v.$] : v)) }

  imports() {
    const t = this.things
    return {
      bgpu_web_alloc: n => {
        const at = this.program.blood_alloc(n, 16) >>> 0
        if (at) this.bytes(at, n).fill(0)
        return at
      },
      bgpu_web_free: at => { this.program.blood_free(at) },
      bgpu_web_copy: (to, from, n) => { new Uint8Array(this.program.memory.buffer).copyWithin(to >>> 0, from >>> 0, (from >>> 0) + (n >>> 0)) },
      bgpu_web_fill: (at, value, n) => { this.bytes(at, n).fill(value) },

      bgpu_web_ready_adapter: (_fast, limitNames, limitLength, limits, _limitCount, featureNames, featureLength, has, _hasCount, about, room) => {
        const adapter = this.adapter
        const numbers = new Float64Array(this.program.memory.buffer, limits >>> 0, _limitCount)
        this.text(limitNames, limitLength).split(',').forEach((name, i) => {
          const missing = name === 'maxImmediateSize' && (!globalThis.GPUComputePassEncoder?.prototype.setImmediates || !globalThis.GPURenderPassEncoder?.prototype.setImmediates)
          numbers[i] = missing ? 0 : adapter.limits[name] ?? 0
        })
        this.text(featureNames, featureLength).split(',').forEach((name, i) => { this.bytes(has, i + 1)[i] = adapter.features.has(name) ? 1 : 0 })
        const i = adapter.info ?? {}
        const says = new TextEncoder().encode(i.description || [i.vendor, i.architecture, i.device].filter(Boolean).join(' ') || 'WebGPU').slice(0, room - 1)
        this.bytes(about, says.length).set(says)
        return this.keep(adapter)
      },
      bgpu_web_ready_device: (adapter, at, n) => {
        if (this.claimed || t[adapter] !== this.adapter || this.lost) return 0
        if (this.json(at, n).requiredFeatures?.some(name => !this.device.features.has(name))) return 0
        this.claimed = true
        return this.keep(this.device)
      },
      bgpu_web_validation_begin: () => {
        this.device.pushErrorScope('internal')
        this.device.pushErrorScope('validation')
      },
      bgpu_web_validation_end: raw => this.endValidation(raw >>> 0),
      bgpu_web_validation_cancel: raw => this.tickets.delete(raw >>> 0),
      bgpu_web_capture_epoch: () => this.epoch,
      bgpu_web_capture_begin: (texture, slot, generation, width, height, pitch) => {
        if (!this.epoch || this.lost || this.captures.has(slot)) return 0
        const r = { epoch: this.epoch, generation, row: width * 4, height, pitch, state: 0 }
        try {
          const d = this.device, encoder = d.createCommandEncoder()
          r.buffer = d.createBuffer({ size: pitch * height, usage: GPUBufferUsage.COPY_DST | GPUBufferUsage.MAP_READ })
          encoder.copyTextureToBuffer({ texture: t[texture] }, { buffer: r.buffer, bytesPerRow: pitch, rowsPerImage: height }, [width, height])
          d.queue.submit([encoder.finish()])
          this.captures.set(slot, r)
          const settle = state => {
            if (this.capture(slot, generation) !== r) return
            r.state = state
            if (r.cancelled) this.finishCapture(slot, r)
          }
          r.buffer.mapAsync(GPUMapMode.READ).then(() => settle(1), () => settle(10))
          return 1
        } catch {
          this.captures.delete(slot)
          r.buffer?.destroy()
          return 0
        }
      },
      bgpu_web_capture_state: (slot, generation) => {
        const r = this.capture(slot, generation)
        if (!r) return this.lost ? 7 : 3
        // Include the owned pixels and PNG scratch in the linear memory ceiling.
        if (r.state === 1 && this.program.memory.buffer.byteLength + 5 * r.row * r.height > 512_000_000) return 9
        return r.state
      },
      bgpu_web_capture_copy: (slot, generation, at, n) => {
        const r = this.capture(slot, generation)
        if (!r || r.state !== 1 || r.cancelled || (n >>> 0) < r.row * r.height) return 0
        try {
          const src = new Uint8Array(r.buffer.getMappedRange()), dst = this.bytes(at, r.row * r.height)
          for (let y = 0; y < r.height; ++y) dst.set(src.subarray(y * r.pitch, y * r.pitch + r.row), y * r.row)
          return 1
        } catch { return 0 }
        finally { this.finishCapture(slot, r) }
      },
      bgpu_web_capture_cancel: (slot, generation) => {
        const r = this.capture(slot, generation)
        if (!r) return
        r.cancelled = true
        if (r.state) this.finishCapture(slot, r)
      },
      bgpu_web_validation_state: (raw, at, room) => {
        const ticket = this.tickets.get(raw >>> 0)
        if (!ticket) return 2
        if (ticket.message) new TextEncoder().encodeInto(ticket.message, this.bytes(at, room))
        return ticket.state
      },
      bgpu_web_lost: () => Number(this.lost),
      bgpu_web_errors: (at, room) => {
        if (!this.errors.length) return 0
        const bytes = new TextEncoder().encode(JSON.stringify(this.errors))
        if (room >= bytes.length) {
          this.bytes(at, bytes.length).set(bytes)
          this.errors.length = 0
        }
        return bytes.length
      },

      bgpu_web_make: (device, kind, at, n) => this.keep(MAKE[kind](t[device], this.json(at, n))),
      bgpu_web_shader: (device, label, labelLength, code, codeLength) =>
        this.keep(t[device].createShaderModule({ label: this.text(label, labelLength), code: this.text(code, codeLength) })),
      bgpu_web_drop: id => this.drop(id),

      bgpu_web_write_buffer: (device, buffer, offset, from, size) => { t[device].queue.writeBuffer(t[buffer], offset, this.program.memory.buffer, from >>> 0, size) },
      bgpu_web_prepare_read: (buffer, offset, size) => {
        const b = t[buffer]
        if (!size) {
          if (b.pendingRead) b.unmap()
          b.pendingRead = undefined
          return
        }
        // Handle rejection now, even when a pending read is cancelled before the next poll.
        b.pendingRead = b.mapAsync(GPUMapMode.READ, offset, size >>> 0).then(() => null, e => e)
      },
      bgpu_web_read_buffer: () => { throw Error('Synchronous WebGPU readback is unavailable') },
      bgpu_web_record: (device, at, n) => this.keep(record(t[device], t, new Uint32Array(this.program.memory.buffer, at >>> 0, n >>> 0))),
      bgpu_web_submit: (device, at, n, fence, value) => {
        const ids = new Uint32Array(this.program.memory.buffer, at >>> 0, n >>> 0), queue = t[device].queue
        queue.submit(Array.from(ids, id => t[id]))
        for (const id of ids) { t[id] = null; this.free.push(id) }
        const f = t[fence], epoch = this.epoch, frame = ++this.frame
        this.submitted = queue.onSubmittedWorkDone().then(() => {
          if (this.epoch === epoch) f.value = Math.max(f.value, value)
        }, error => {
          if (this.epoch === epoch) this.report('submit', 'gpu.submit', error, 0, frame)
        })
      },
      bgpu_web_fence: () => this.keep({ value: 0 }),
      bgpu_web_fence_value: fence => t[fence].value,

      bgpu_web_canvas: id => {
        const canvas = document.querySelector(`canvas[data-raw-handle="${id}"]`), context = canvas?.getContext('webgpu')
        return context ? this.keep({ canvas, context }) : 0
      },
      bgpu_web_likes_bgra: () => (this.gpu.getPreferredCanvasFormat() === 'bgra8unorm' ? 1 : 0),
      bgpu_web_configure: (surface, at, n) => {
        const { width, height, ...how } = this.json(at, n), { canvas, context } = t[surface]
        canvas.width = width
        canvas.height = height
        context.configure(how)
      },
      bgpu_web_unconfigure: surface => { this.drop(t[surface].frame); t[surface].context.unconfigure() },
      bgpu_web_frame: surface => {
        try {
          this.drop(t[surface].frame)
          const texture = t[surface].context.getCurrentTexture()
          texture.isFrame = t[surface]
          return (t[surface].frame = this.keep(texture))
        } catch (e) { this.report('canvas', 'gpu.surface', e); return 0 }
      },
    }
  }
}

/** By the numbers of `Kind` in `js.blood`. */
const MAKE = [
  (d, x) => d.createBuffer(x),
  (d, x) => d.createTexture(x),
  (_, { texture, ...x }) => texture.createView(x),
  (d, x) => d.createSampler(x),
  (d, x) => {
    const layout = d.createBindGroupLayout(x)
    // For bind groups: which of their lists each binding is in.
    layout.lists = new Map(x.entries.map(e => [e.binding, e.buffer ? 'buffers' : e.sampler ? 'samplers' : 'textures']))
    return layout
  },
  (d, x) => d.createPipelineLayout(x),
  (d, x) => d.createBindGroup({ label: x.label, layout: x.layout, entries: x.entries.map(([binding, i]) => ({ binding, resource: x[x.layout.lists.get(binding)][i] })) }),
  (d, x) => d.createRenderPipeline(x),
  (d, x) => d.createComputePipeline(x),
  (d, x) => d.createQuerySet(x),
]

// The bits of `AttachmentOps`.
const LOAD = 1, STORE = 8
const loads = ops => (ops & LOAD ? 'load' : 'clear')
const stores = ops => (ops & STORE ? 'store' : 'discard')

/** Reads the words of a `CommandEncoder`, whose numbers are in `command.blood`. */
function record(device, t, words) {
  const encoder = device.createCommandEncoder(), floats = new Float32Array(words.buffer, words.byteOffset, words.length), end = words.length
  const double = new DataView(new ArrayBuffer(8))
  let i = 0, pass
  // Groups can go from one command buffer to the next in bgpu, and not in WebGPU, so each has its own ends here.
  const groups = [0, 0], open = () => (pass ? 1 : 0)
  const long = () => words[i++] + words[i++] * 4294967296
  const number = () => { double.setUint32(0, words[i++], true); double.setUint32(4, words[i++], true); return double.getFloat64(0, true) }
  const place = () => ({ texture: t[words[i++]], mipLevel: words[i++], origin: [words[i++], words[i++], words[i++]], aspect: ['all', 'depth-only', 'stencil-only'][words[i++]] })
  const rows = () => ({ buffer: t[words[i++]], offset: long(), bytesPerRow: words[i++] || undefined, rowsPerImage: words[i++] || undefined })
  const extent = () => [words[i++], words[i++], words[i++]]
  const text = () => {
    const n = words[i++], at = words.byteOffset + i * 4
    i += (n + 3) >> 2
    return new TextDecoder().decode(new Uint8Array(words.buffer, at, n))
  }
  const timestamps = () => {
    const querySet = t[words[i++]], first = words[i++], last = words[i++]
    return querySet ? { querySet, beginningOfPassWriteIndex: first === NONE ? undefined : first, endOfPassWriteIndex: last === NONE ? undefined : last } : undefined
  }

  while (i < end) {
    switch (words[i++]) {
      case 1: encoder.clearBuffer(t[words[i++]], long(), long()); break
      case 2: encoder.copyBufferToBuffer(t[words[i++]], long(), t[words[i++]], long(), long()); break
      case 3: encoder.copyTextureToTexture(place(), place(), extent()); break
      case 4: encoder.copyBufferToTexture(rows(), place(), extent()); break
      case 5: encoder.copyTextureToBuffer(place(), rows(), extent()); break
      case 6: encoder.resolveQuerySet(t[words[i++]], words[i++], words[i++], t[words[i++]], long()); break
      case 7: (pass ?? encoder).insertDebugMarker(text()); break
      case 8: (pass ?? encoder).pushDebugGroup(text()); groups[open()]++; break
      case 9: if (groups[open()]) { (pass ?? encoder).popDebugGroup(); groups[open()]-- } break
      case 10: {
        const how = { timestampWrites: timestamps(), occlusionQuerySet: t[words[i++]] ?? undefined, colorAttachments: [] }
        for (let n = words[i++]; n > 0; n--) {
          const view = t[words[i++]]
          if (!view) { how.colorAttachments.push(null); continue }
          const resolveTarget = t[words[i++]] ?? undefined, slice = words[i++], ops = words[i++]
          // In Chrome, discarding one depth slice can discard the whole mip. Preserve its other slices.
          // bgpu-core clears the discarded slice before its next use or at the end of the submission.
          const storeOp = slice === NONE ? stores(ops) : 'store'
          how.colorAttachments.push({ view, resolveTarget, depthSlice: slice === NONE ? undefined : slice, loadOp: loads(ops), storeOp, clearValue: [number(), number(), number(), number()] })
        }
        const view = t[words[i++]]
        if (view) {
          const has = words[i++], depth = words[i++], stencil = words[i++], a = { view, depthReadOnly: (has & 4) !== 0, stencilReadOnly: (has & 8) !== 0, depthClearValue: floats[i++], stencilClearValue: words[i++] }
          if (has & 1 && !(has & 4)) { a.depthLoadOp = loads(depth); a.depthStoreOp = stores(depth) }
          if (has & 2 && !(has & 8)) { a.stencilLoadOp = loads(stencil); a.stencilStoreOp = stores(stencil) }
          how.depthStencilAttachment = a
        }
        pass = encoder.beginRenderPass(how)
        break
      }
      case 11:
        for (; groups[1]; groups[1]--) pass.popDebugGroup()
        pass.end()
        pass = undefined
        break
      case 12: pass = encoder.beginComputePass({ timestampWrites: timestamps() }); break
      case 13: {
        const index = words[i++], group = t[words[i++]], n = words[i++]
        if (n) pass.setBindGroup(index, group, words, i, n)
        else pass.setBindGroup(index, group)
        i += n
        break
      }
      case 14: pass.setPipeline(t[words[i++]]); break
      case 15: pass.setIndexBuffer(t[words[i++]], words[i++] ? 'uint32' : 'uint16', long(), long()); break
      case 16: pass.setVertexBuffer(words[i++], t[words[i++]], long(), long()); break
      case 17: pass.setViewport(floats[i], floats[i + 1], floats[i + 2], floats[i + 3], floats[i + 4], floats[i + 5]); i += 6; break
      case 18: pass.setScissorRect(words[i++], words[i++], words[i++], words[i++]); break
      case 19: pass.setStencilReference(words[i++]); break
      case 20: pass.setBlendConstant([floats[i], floats[i + 1], floats[i + 2], floats[i + 3]]); i += 4; break
      case 21: pass.draw(words[i++], words[i++], words[i++], words[i++]); break
      case 22: pass.drawIndexed(words[i++], words[i++], words[i++], words[i++] | 0, words[i++]); break
      case 23: pass.drawIndirect(t[words[i++]], long()); break
      case 24: pass.drawIndexedIndirect(t[words[i++]], long()); break
      case 25: pass.dispatchWorkgroups(words[i++], words[i++], words[i++]); break
      case 26: pass.dispatchWorkgroupsIndirect(t[words[i++]], long()); break
      case 27: pass.beginOcclusionQuery(words[i++]); break
      case 28: pass.endOcclusionQuery(); break
      case 29: {
        const offset = words[i++], n = words[i++]
        pass.setImmediates(offset, words.subarray(i, i + n))
        i += n
        break
      }
      default: throw Error(`bgpu: no command ${words[i - 1]}`)
    }
  }
  for (; groups[0]; groups[0]--) encoder.popDebugGroup()
  return encoder.finish()
}
