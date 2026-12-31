#!/usr/bin/env python3
# flow-original.py SHADER.wgsl: what the originals of the picture really draw, for test/flow.c. Writes some pixels of it to
# flow-original.h, next to this file. SHADER.wgsl is flowengine-wgpu/src/shader.wgsl, unchanged.
# The other original is written for Metal, and only a Mac has that: flow-box.wgsl is its twin, made by hand.
#   Both run in a Chrome without a window, on the processor (WebGPU, SwiftShader), with the page at the end of this file.
#   CHROME=NAME if it is not google-chrome. KEEP=FOLDER keeps the whole pictures there, 4 bytes for each pixel: r g b a.
import http.server
import json
import math
import os
import random
import shutil
import signal
import subprocess
import sys
import tempfile
import threading

here = os.path.dirname(os.path.abspath(__file__))
WIDTH, HEIGHT, PIXELS = 1280, 720, 256
rnd = random.Random(7)


def speech(loud, voice=180):    # overtones of a voice, louder at the formants
    hz = [i * 46.875 for i in range(256)]
    tones = [sum(math.exp(-((f - voice * k) / 38) ** 2) for k in range(1, 24)) for f in hz]
    form = [sum(a * math.exp(-((f - c) / w) ** 2) for a, c, w in ((1, 500, 260), (.8, 1500, 380), (.55, 2600, 500), (.3, 3600, 700))) for f in hz]
    return [int(min(255, max(0, loud * (40 + 210 * min(1, t) * (.25 + f) - i * .1)))) for i, (t, f) in enumerate(zip(tones, form))]


def noise(low, high):
    return [rnd.randint(low, high) for _ in range(256)]


silent, full, comb = [0] * 256, [255] * 256, [255 if i % 9 < 3 else 20 for i in range(256)]
#          name       time     level peak  bass  voice flip box power spectrum               rest breath, else 0
cases = [('quiet',      3.7,     0,    0,    0,    0,    0, 0, 0, silent),
         ('quiet late', 1234.5,  0.01, 0.02, 0.05, 0,    1, 0, 0, noise(0, 40)),
         ('talk in',    12.25,   0.32, 0.45, 0.55, 0.8,  0, 0, 0, speech(1.0)),
         ('talk out',   12.25,   0.32, 0.45, 0.55, 0.8,  1, 0, 0, speech(1.0)),
         ('talk later', 47.9,    0.5,  0.7,  0.62, 1,    1, 0, 0, speech(1.1, 130)),
         ('loud in',    100,     1,    1,    1,    1,    0, 0, 0, full),
         ('loud out',   100,     1,    1,    1,    1,    1, 0, 0, full),
         ('comb in',    777.7,   0.6,  0.9,  0.4,  0.5,  0, 0, 0, comb),
         ('noise out',  2718.28, 0.2,  0.3,  0.3,  0.1,  1, 0, 0, noise(60, 200)),
         ('hour',       3599.5,  0.15, 0.25, 0.2,  0.35, 0, 0, 0, speech(0.7, 220)),
         ('box quiet',  3.7,     0,    0,    0,    0,    1, 1, 0, silent),
         ('box talk',   12.25,   0.32, 0.45, 0.55, 0.8,  1, 1, 0, speech(1.0)),
         ('box later',  47.9,    0.5,  0.7,  0.62, 1,    1, 1, 0, speech(1.1, 130)),
         ('box loud',   100,     1,    1,    1,    1,    1, 1, 0, full),
         ('box in',     777.7,   0.6,  0.9,  0.4,  0.5,  0, 1, 0, comb),
         ('box noise',  2718.28, 0.2,  0.3,  0.3,  0.1,  1, 1, 0, noise(60, 200)),
         ('box held',   13.1,    0.4,  0.6,  0.55, 0.9,  1, 1, 1, speech(1.0)),
         ('box rising', 13.1,    0.4,  0.6,  0.55, 0.9,  1, 1, 0.45, speech(1.0)),
         ('box start',  500.2,   0.1,  0.2,  0.2,  0.3,  1, 1, 0.08, speech(0.8, 220)),
         ('box calms',  600.9,   0.1,  0.3,  0.15, 0.25, 1, 1, 0, speech(0.6, 150),          0.4, 0.5),
         ('box rests',  47.9,    0,    0.02, 0,    0,    1, 1, 0, noise(0, 40),              1,   1)]
cases = [c if len(c) > 10 else (*c, 0, 0) for c in cases]


def draw(shader, some, folder):
    done, result = threading.Event(), []
    job = dict(width=WIDTH, height=HEIGHT, cases=[dict(u=[*c[1:5], WIDTH, HEIGHT, *c[5:9], *c[10:]], spectrum=c[9]) for c in some])
    files = {'/': ('text/html', PAGE.encode()), '/job.json': ('application/json', json.dumps(job).encode()),
             '/shader.wgsl': ('text/plain', open(shader, 'rb').read())}

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def answer(self, kind, body):
            self.send_response(200)
            self.send_header('Content-Type', kind)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            self.answer(*files.get(self.path, ('text/plain', b'')))

        def do_POST(self):
            body = self.rfile.read(int(self.headers['Content-Length']))
            if self.path == '/say':
                print(' ', body.decode())
            elif self.path == '/done':
                result.append(body)
            else:
                with open(os.path.join(folder, some[int(self.path[1:])][0]), 'wb') as f:
                    f.write(body)
            self.answer('text/plain', b'')
            if self.path == '/done':
                done.set()

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    profile = tempfile.mkdtemp(prefix='flow-chrome-')
    chrome = subprocess.Popen([os.environ.get('CHROME', 'google-chrome'), '--headless=new', '--no-first-run', '--disable-extensions',
                               '--disable-background-networking', '--disable-sync', f'--user-data-dir={profile}', '--enable-unsafe-webgpu',
                               '--use-webgpu-adapter=swiftshader', '--enable-features=Vulkan', f'http://127.0.0.1:{server.server_port}/'],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    done.wait(300)
    os.killpg(chrome.pid, signal.SIGTERM)
    chrome.wait(20)
    shutil.rmtree(profile, ignore_errors=True)
    server.shutdown()
    if result != [b'ok']:
        sys.exit(f'{shader}: Chrome did not draw it')


def places():                   # the first half all over the picture, the second half where the orb is. test/flow.c does the same
    for i in range(PIXELS):
        x, y = (0.5 + i * 0.7548776662466927) % 1, (0.5 + i * 0.5698402909980532) % 1
        yield (int(x * WIDTH), int(y * HEIGHT)) if i < PIXELS / 2 else (int((WIDTH - HEIGHT) / 2 + x * HEIGHT), int(y * HEIGHT))


def main():
    folder = os.environ.get('KEEP') or tempfile.mkdtemp(prefix='flow-original-')
    os.makedirs(folder, exist_ok=True)
    draw(sys.argv[1], [c for c in cases if not c[7]], folder)
    draw(os.path.join(here, 'flow-box.wgsl'), [c for c in cases if c[7]], folder)
    lines = ['// Pixels of the pictures that the original shaders draw. Made by flow-original.py, which says how: do not edit.',
             f'enum {{ ORIGINAL_WIDTH = {WIDTH}, ORIGINAL_HEIGHT = {HEIGHT}, ORIGINAL_PIXELS = {PIXELS} }};',
             'static const struct { const char *name; float look[10]; const char *spectrum, *pixels; } originals[] = {    // both in hex']
    for case in cases:
        name, numbers, spectrum = case[0], case[1:9] + case[10:], case[9]
        with open(os.path.join(folder, name), 'rb') as f:
            picture = f.read()
        pixels = ''.join(picture[at:at + 3].hex() for at in ((y * WIDTH + x) * 4 for x, y in places()))
        lines.append(f'    {{ "{name}", {{ {", ".join(f"{float(n)}f" for n in numbers)} }},')
        for what, end in ((bytes(spectrum).hex(), ','), (pixels, ' },')):
            parts = [what[i:i + 128] for i in range(0, len(what), 128)]
            lines += [f'      "{p}"' + (end if p is parts[-1] else '') for p in parts]
    with open(os.path.join(here, 'flow-original.h'), 'w') as f:
        f.write('\n'.join(lines + ['};', '']))
    if not os.environ.get('KEEP'):
        shutil.rmtree(folder)
    print(f'flow-original.h: {len(cases)} pictures, {PIXELS} pixels of each')


PAGE = '''<!doctype html><meta charset="utf-8"><title>flow</title><script type="module">
const post = (path, body) => fetch(path, { method: 'POST', body });
try {
  const adapter = await navigator.gpu.requestAdapter(), device = await adapter.requestDevice();
  await post('/say', `${adapter.info.vendor} ${adapter.info.architecture} ${adapter.info.description}`);
  device.addEventListener('uncapturederror', e => post('/say', 'error: ' + e.error.message));
  const { width, height, cases } = await (await fetch('/job.json')).json(), format = 'rgba8unorm';
  const module = device.createShaderModule({ code: await (await fetch('/shader.wgsl')).text() });
  const stage = GPUShaderStage.FRAGMENT, layout = device.createBindGroupLayout({ entries: [
    { binding: 0, visibility: stage, buffer: { type: 'uniform' } }, { binding: 1, visibility: stage, texture: {} }, { binding: 2, visibility: stage, sampler: {} }] });
  const uniforms = device.createBuffer({ size: 48, usage: GPUBufferUsage.UNIFORM | GPUBufferUsage.COPY_DST });
  const spectrum = device.createTexture({ size: [256, 1], format: 'r8unorm', usage: GPUTextureUsage.TEXTURE_BINDING | GPUTextureUsage.COPY_DST });
  const sampler = device.createSampler({ magFilter: 'linear', minFilter: 'linear' });           // as in flowengine-wgpu/src/main.rs
  const group = device.createBindGroup({ layout, entries: [
    { binding: 0, resource: { buffer: uniforms } }, { binding: 1, resource: spectrum.createView() }, { binding: 2, resource: sampler }] });
  const pipeline = await device.createRenderPipelineAsync({ layout: device.createPipelineLayout({ bindGroupLayouts: [layout] }),
    vertex: { module, entryPoint: 'vs_main' }, fragment: { module, entryPoint: 'fs_main', targets: [{ format }] } });
  const target = device.createTexture({ size: [width, height], format, usage: GPUTextureUsage.RENDER_ATTACHMENT | GPUTextureUsage.COPY_SRC });
  const back = device.createBuffer({ size: width * 4 * height, usage: GPUBufferUsage.MAP_READ | GPUBufferUsage.COPY_DST });
  for (const [i, c] of cases.entries()) {
    device.queue.writeBuffer(uniforms, 0, new Float32Array(c.u));
    device.queue.writeTexture({ texture: spectrum }, new Uint8Array(c.spectrum), { bytesPerRow: 256 }, [256, 1]);
    const commands = device.createCommandEncoder();
    const pass = commands.beginRenderPass({ colorAttachments: [{ view: target.createView(), loadOp: 'clear', storeOp: 'store' }] });
    pass.setPipeline(pipeline);
    pass.setBindGroup(0, group);
    pass.draw(3);
    pass.end();
    commands.copyTextureToBuffer({ texture: target }, { buffer: back, bytesPerRow: width * 4 }, [width, height]);
    device.queue.submit([commands.finish()]);
    await back.mapAsync(GPUMapMode.READ);
    await post('/' + i, back.getMappedRange().slice(0));
    back.unmap();
  }
  await post('/done', 'ok');
} catch (e) { await post('/say', 'failed: ' + e.message); await post('/done', 'failed'); }
</script>'''

main()
