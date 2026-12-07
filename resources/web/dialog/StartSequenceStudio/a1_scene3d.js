// Bambu Lab A1 Start Sequence Studio — Self-Contained WebGL2 3D Bedslinger Renderer
// Zero external dependencies (no Three.js / no CDN). True bedslinger kinematics:
// - Heated build plate + bed-local extruded trails + probe markers slide along Y.
// - Dual Z pillars & base rails stay stationary; X gantry raises/lowers in Z.
// - Toolhead carriage slides along X on the Z gantry, staying at world Y = 0 so the nozzle
//   tip accurately contacts (x, y, z) on the moving heated build plate.
(function (root) {
  "use strict";

  // Minimal 3D matrix & vector helpers (column-major Float32Array for WebGL)
  const M4 = {
    identity: function () {
      const m = new Float32Array(16);
      m[0] = m[5] = m[10] = m[15] = 1;
      return m;
    },
    multiply: function (a, b) {
      const o = new Float32Array(16);
      for (let c = 0; c < 4; c++) {
        for (let r = 0; r < 4; r++) {
          o[c * 4 + r] =
            a[0 * 4 + r] * b[c * 4 + 0] +
            a[1 * 4 + r] * b[c * 4 + 1] +
            a[2 * 4 + r] * b[c * 4 + 2] +
            a[3 * 4 + r] * b[c * 4 + 3];
        }
      }
      return o;
    },
    perspective: function (fovRad, aspect, near, far) {
      const f = 1.0 / Math.tan(fovRad * 0.5);
      const nf = 1.0 / (near - far);
      const o = new Float32Array(16);
      o[0] = f / Math.max(0.01, aspect);
      o[5] = f;
      o[10] = (far + near) * nf;
      o[11] = -1;
      o[14] = (2 * far * near) * nf;
      return o;
    },
    lookAt: function (eye, target, up) {
      let zx = eye[0] - target[0], zy = eye[1] - target[1], zz = eye[2] - target[2];
      let rl = 1 / Math.max(1e-6, Math.hypot(zx, zy, zz));
      zx *= rl; zy *= rl; zz *= rl;
      let xx = up[1] * zz - up[2] * zy;
      let xy = up[2] * zx - up[0] * zz;
      let xz = up[0] * zy - up[1] * zx;
      rl = 1 / Math.max(1e-6, Math.hypot(xx, xy, xz));
      xx *= rl; xy *= rl; xz *= rl;
      const yx = zy * xz - zz * xy;
      const yy = zz * xx - zx * xz;
      const yz = zx * xy - zy * xx;
      const o = new Float32Array(16);
      o[0] = xx; o[1] = yx; o[2] = zx; o[3] = 0;
      o[4] = xy; o[5] = yy; o[6] = zy; o[7] = 0;
      o[8] = xz; o[9] = yz; o[10] = zz; o[11] = 0;
      o[12] = -(xx * eye[0] + xy * eye[1] + xz * eye[2]);
      o[13] = -(yx * eye[0] + yy * eye[1] + yz * eye[2]);
      o[14] = -(zx * eye[0] + zy * eye[1] + zz * eye[2]);
      o[15] = 1;
      return o;
    },
    translate: function (x, y, z) {
      const o = M4.identity();
      o[12] = x; o[13] = y; o[14] = z;
      return o;
    },
    scale: function (sx, sy, sz) {
      const o = M4.identity();
      o[0] = sx; o[5] = sy; o[10] = sz;
      return o;
    },
    rotateZ: function (rad) {
      const o = M4.identity();
      const c = Math.cos(rad), s = Math.sin(rad);
      o[0] = c; o[1] = s; o[4] = -s; o[5] = c;
      return o;
    },
    trs: function (tx, ty, tz, sx, sy, sz) {
      const o = new Float32Array(16);
      o[0] = sx; o[5] = sy; o[10] = sz; o[15] = 1;
      o[12] = tx; o[13] = ty; o[14] = tz;
      return o;
    }
  };

  function compileShader(gl, type, src) {
    const sh = gl.createShader(type);
    gl.shaderSource(sh, src);
    gl.compileShader(sh);
    if (!gl.getShaderParameter(sh, gl.COMPILE_STATUS)) {
      console.error("Shader compile error:", gl.getShaderInfoLog(sh));
      gl.deleteShader(sh);
      return null;
    }
    return sh;
  }

  function createProgram(gl, vsSrc, fsSrc) {
    const vs = compileShader(gl, gl.VERTEX_SHADER, vsSrc);
    const fs = compileShader(gl, gl.FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) return null;
    const prog = gl.createProgram();
    gl.attachShader(prog, vs);
    gl.attachShader(prog, fs);
    gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) {
      console.error("Program link error:", gl.getProgramInfoLog(prog));
      return null;
    }
    return prog;
  }

  // Unit cube [-0.5..0.5]^3 with normals (36 verts)
  function buildUnitCubeData() {
    const faces = [
      { n: [ 0,  0,  1], v: [[-.5,-.5,.5],[.5,-.5,.5],[.5,.5,.5],[-.5,.5,.5]] },
      { n: [ 0,  0, -1], v: [[.5,-.5,-.5],[-.5,-.5,-.5],[-.5,.5,-.5],[.5,.5,-.5]] },
      { n: [ 0,  1,  0], v: [[-.5,.5,.5],[.5,.5,.5],[.5,.5,-.5],[-.5,.5,-.5]] },
      { n: [ 0, -1,  0], v: [[-.5,-.5,-.5],[.5,-.5,-.5],[.5,-.5,.5],[-.5,-.5,.5]] },
      { n: [ 1,  0,  0], v: [[.5,-.5,.5],[.5,-.5,-.5],[.5,.5,-.5],[.5,.5,.5]] },
      { n: [-1,  0,  0], v: [[-.5,-.5,-.5],[-.5,-.5,.5],[-.5,.5,.5],[-.5,.5,-.5]] }
    ];
    const data = [];
    for (const f of faces) {
      const idx = [0, 1, 2, 0, 2, 3];
      for (const k of idx) {
        data.push(f.v[k][0], f.v[k][1], f.v[k][2], f.n[0], f.n[1], f.n[2]);
      }
    }
    return new Float32Array(data);
  }

  // Unit cone tip at z=0, base radius 0.5 at z=1
  function buildUnitConeData(segs) {
    const n = segs || 16;
    const data = [];
    for (let i = 0; i < n; i++) {
      const a0 = (i / n) * Math.PI * 2;
      const a1 = ((i + 1) / n) * Math.PI * 2;
      const c0 = Math.cos(a0), s0 = Math.sin(a0);
      const c1 = Math.cos(a1), s1 = Math.sin(a1);
      const cm = Math.cos((a0 + a1) * 0.5), sm = Math.sin((a0 + a1) * 0.5);
      // Side triangle
      data.push(0, 0, 0, cm * 0.89, sm * 0.89, -0.45);
      data.push(c0 * 0.5, s0 * 0.5, 1, c0 * 0.89, s0 * 0.89, -0.45);
      data.push(c1 * 0.5, s1 * 0.5, 1, c1 * 0.89, s1 * 0.89, -0.45);
      // Cap triangle
      data.push(0, 0, 1, 0, 0, 1);
      data.push(c1 * 0.5, s1 * 0.5, 1, 0, 0, 1);
      data.push(c0 * 0.5, s0 * 0.5, 1, 0, 0, 1);
    }
    return new Float32Array(data);
  }

  function nozzleThermalColor(tempC) {
    if (tempC < 60) return [0.58, 0.62, 0.68];
    if (tempC < 150) {
      const f = (tempC - 60) / 90;
      return [0.58 + 0.37 * f, 0.62 + 0.08 * f, 0.68 - 0.55 * f];
    }
    const f = Math.min(1, (tempC - 150) / 90);
    return [0.95 + 0.05 * f, 0.70 - 0.42 * f, 0.13 - 0.08 * f];
  }

  function bedThermalTint(tempC) {
    const f = Math.max(0, Math.min(1, (tempC - 30) / 70));
    return [0.16 + 0.28 * f, 0.17 + 0.04 * f, 0.19 - 0.06 * f];
  }

  const SEG_COLORS = {
    travel:        [0.32, 0.74, 0.86, 0.42],
    extrude_prime: [0.18, 0.92, 0.48, 1.0],
    purge:         [0.88, 0.30, 0.94, 1.0],
    wipe_scrub:    [0.98, 0.68, 0.12, 1.0],
    probe:         [0.24, 0.56, 0.98, 1.0],
    home:          [0.45, 0.82, 0.98, 0.55],
    ams:           [0.95, 0.35, 0.62, 0.9],
    vibe:          [0.72, 0.42, 0.98, 0.9],
    error:         [1.0,  0.18, 0.22, 1.0]
  };

  function A1Scene3D(canvas, opts) {
    this.canvas = canvas;
    this.printer = Object.assign({ bed_x: 256, bed_y: 256, max_z: 256 }, (opts && opts.printer) || {});
    this.layers = {
      frame: true,
      zones: true,
      travel: true,
      ghost: true,
      probes: true
    };
    this.camera = {
      yaw: 0.72,
      pitch: 0.52,
      dist: 520,
      target: [128, 0, 75],
      followNozzle: false
    };
    this.sim = null;
    this.errorSegIds = new Set();
    this.state = {
      t: 0,
      p: [128, 128, 10],
      nozzleTemp: 24,
      bedTemp: 24,
      fanPct: 0,
      type: "idle",
      segment: null,
      segmentIndex: -1
    };
    this.fanAngle = 0;
    this.clockMs = 0;
    this.poopDrops = []; // Falling poop particles kicked off the left wiper
    this.lastPurgePos = null;
    this.poopBlobSize = 0;

    this._initGL();
    this._bindCameraControls();
  }

  A1Scene3D.prototype._initGL = function () {
    const gl = this.canvas.getContext("webgl2", { antialias: true, alpha: false }) ||
               this.canvas.getContext("webgl", { antialias: true, alpha: false });
    this.gl = gl;
    if (!gl) return;

    const solidVS = `
      attribute vec3 aPos;
      attribute vec3 aNorm;
      uniform mat4 uVP;
      uniform mat4 uModel;
      varying vec3 vNorm;
      varying vec3 vWorld;
      void main() {
        vec4 wp = uModel * vec4(aPos, 1.0);
        vWorld = wp.xyz;
        vNorm = normalize(mat3(uModel) * aNorm);
        gl_Position = uVP * wp;
      }
    `;
    const solidFS = `
      precision mediump float;
      varying vec3 vNorm;
      varying vec3 vWorld;
      uniform vec4 uColor;
      uniform float uEmissive;
      void main() {
        vec3 n = normalize(vNorm);
        vec3 l1 = normalize(vec3(0.45, -0.55, 0.72));
        vec3 l2 = normalize(vec3(-0.6, 0.4, 0.45));
        float d1 = max(dot(n, l1), 0.0);
        float d2 = max(dot(n, l2), 0.0) * 0.35;
        float shade = mix(0.32 + d1 * 0.62 + d2, 1.0, uEmissive);
        gl_FragColor = vec4(uColor.rgb * shade, uColor.a);
      }
    `;

    const lineVS = `
      attribute vec3 aPos;
      attribute vec4 aColor;
      uniform mat4 uVP;
      uniform mat4 uModel;
      varying vec4 vColor;
      void main() {
        vColor = aColor;
        gl_Position = uVP * uModel * vec4(aPos, 1.0);
        gl_PointSize = 7.0;
      }
    `;
    const lineFS = `
      precision mediump float;
      varying vec4 vColor;
      void main() {
        gl_FragColor = vColor;
      }
    `;

    this.solidProg = createProgram(gl, solidVS, solidFS);
    this.lineProg = createProgram(gl, lineVS, lineFS);

    // Geometry buffers
    const cubeData = buildUnitCubeData();
    this.cubeBuf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, this.cubeBuf);
    gl.bufferData(gl.ARRAY_BUFFER, cubeData, gl.STATIC_DRAW);
    this.cubeVerts = cubeData.length / 6;

    const coneData = buildUnitConeData(18);
    this.coneBuf = gl.createBuffer();
    gl.bindBuffer(gl.ARRAY_BUFFER, this.coneBuf);
    gl.bufferData(gl.ARRAY_BUFFER, coneData, gl.STATIC_DRAW);
    this.coneVerts = coneData.length / 6;

    this.dynLineBuf = gl.createBuffer();
    this.gridBuf = gl.createBuffer();
    this._rebuildBedGrid();
  };

  A1Scene3D.prototype._rebuildBedGrid = function () {
    const gl = this.gl;
    if (!gl) return;
    const bx = this.printer.bed_x;
    const by = this.printer.bed_y;
    const verts = [];
    const pushLine = function (x0, y0, z0, x1, y1, z1, r, g, b, a) {
      verts.push(x0, y0, z0, r, g, b, a, x1, y1, z1, r, g, b, a);
    };
    const step = 16;
    for (let x = 0; x <= bx; x += step) {
      const major = (x % 64 === 0);
      const c = major ? 0.34 : 0.24;
      pushLine(x, 0, 0.25, x, by, 0.25, c, c + 0.02, c + 0.04, 0.75);
    }
    for (let y = 0; y <= by; y += step) {
      const major = (y % 64 === 0);
      const c = major ? 0.34 : 0.24;
      pushLine(0, y, 0.25, bx, y, 0.25, c, c + 0.02, c + 0.04, 0.75);
    }
    // Bed outline accent
    pushLine(0, 0, 0.35, bx, 0, 0.35, 0.0, 0.65, 0.58, 0.9);
    pushLine(bx, 0, 0.35, bx, by, 0.35, 0.0, 0.65, 0.58, 0.9);
    pushLine(bx, by, 0.35, 0, by, 0.35, 0.0, 0.65, 0.58, 0.9);
    pushLine(0, by, 0.35, 0, 0, 0.35, 0.0, 0.65, 0.58, 0.9);

    this.gridData = new Float32Array(verts);
    this.gridVertCount = verts.length / 7;
    gl.bindBuffer(gl.ARRAY_BUFFER, this.gridBuf);
    gl.bufferData(gl.ARRAY_BUFFER, this.gridData, gl.STATIC_DRAW);
  };

  A1Scene3D.prototype._bindCameraControls = function () {
    const self = this;
    const el = this.canvas;
    let dragging = false;
    let mode = "orbit";
    let lx = 0, ly = 0;

    el.addEventListener("contextmenu", function (e) { e.preventDefault(); });
    el.addEventListener("pointerdown", function (e) {
      dragging = true;
      mode = (e.button === 2 || e.shiftKey) ? "pan" : "orbit";
      lx = e.clientX;
      ly = e.clientY;
      self.camera.followNozzle = false;
      try { el.setPointerCapture(e.pointerId); } catch (_) {}
    });
    el.addEventListener("pointermove", function (e) {
      if (!dragging) return;
      const dx = e.clientX - lx;
      const dy = e.clientY - ly;
      lx = e.clientX;
      ly = e.clientY;
      if (mode === "orbit") {
        self.camera.yaw -= dx * 0.0075;
        self.camera.pitch = Math.max(0.08, Math.min(1.50, self.camera.pitch + dy * 0.0075));
      } else {
        const panScale = self.camera.dist * 0.0014;
        const cy = Math.cos(self.camera.yaw), sy = Math.sin(self.camera.yaw);
        self.camera.target[0] -= (dx * sy) * panScale;
        self.camera.target[1] += (dx * cy) * panScale;
        self.camera.target[2] += dy * panScale;
      }
    });
    el.addEventListener("pointerup", function () { dragging = false; });
    el.addEventListener("pointercancel", function () { dragging = false; });
    el.addEventListener("wheel", function (e) {
      e.preventDefault();
      const factor = e.deltaY > 0 ? 1.1 : 0.91;
      self.camera.dist = Math.max(110, Math.min(1100, self.camera.dist * factor));
    }, { passive: false });
  };

  A1Scene3D.prototype.setCameraPreset = function (preset) {
    const bx = this.printer.bed_x;
    this.camera.followNozzle = false;
    if (preset === "iso") {
      this.camera.yaw = 0.72; this.camera.pitch = 0.52; this.camera.dist = 520;
      this.camera.target = [bx * 0.5, 0, 65];
    } else if (preset === "top") {
      this.camera.yaw = 0.001; this.camera.pitch = 1.48; this.camera.dist = 470;
      this.camera.target = [bx * 0.5, 0, 10];
    } else if (preset === "wiper") {
      this.camera.yaw = 1.15; this.camera.pitch = 0.42; this.camera.dist = 195;
      this.camera.target = [-28, 0, 20];
    } else if (preset === "brush") {
      this.camera.yaw = 2.65; this.camera.pitch = 0.46; this.camera.dist = 220;
      this.camera.target = [bx * 0.5, -125, 16];
    } else if (preset === "follow") {
      this.camera.followNozzle = true;
      this.camera.dist = 230;
      this.camera.pitch = 0.48;
    }
  };

  A1Scene3D.prototype.setLayer = function (name, visible) {
    this.layers[name] = !!visible;
  };

  A1Scene3D.prototype.setSimulation = function (sim, errorSegIds) {
    this.sim = sim;
    this.errorSegIds = errorSegIds || new Set();
    this.poopDrops = [];
    this.poopBlobSize = 0;
  };

  A1Scene3D.prototype.setPrinter = function (printer) {
    this.printer = Object.assign({ bed_x: 256, bed_y: 256, max_z: 256 }, printer || {});
    this._rebuildBedGrid();
  };

  A1Scene3D.prototype.updateState = function (sample, dtSec) {
    this.state = sample;
    this.clockMs += (dtSec || 0.016) * 1000;
    const fanSpeed = (sample.fanPct || 0) * 0.25;
    this.fanAngle += fanSpeed * (dtSec || 0.016);

    // Track purge poop blob growth & flick detachment in the left wiper zone
    if (sample.segment && sample.type === "purge") {
      if (sample.segment.eDelta > 0.1) {
        this.poopBlobSize = Math.min(8.5, this.poopBlobSize + sample.segment.eDelta * 0.025);
      } else if (this.poopBlobSize > 1.5 && Math.abs(sample.segment.p1[0] - sample.segment.p0[0]) > 12) {
        // Rapid X-flick across wiper detaches poop!
        this.poopDrops.push({
          x: sample.p[0] - 8,
          y: 0,
          z: sample.p[2],
          vx: -28,
          vz: 14,
          size: this.poopBlobSize,
          life: 2.2
        });
        this.poopBlobSize = 0.6;
      }
    } else if (sample.p && sample.p[0] > 0) {
      this.poopBlobSize = Math.max(0, this.poopBlobSize - (dtSec || 0.016) * 6);
    }

    // Step falling poop particles
    const dt = dtSec || 0.016;
    for (let i = this.poopDrops.length - 1; i >= 0; i--) {
      const d = this.poopDrops[i];
      d.x += d.vx * dt;
      d.vz -= 98 * dt;
      d.z = Math.max(-22, d.z + d.vz * dt);
      d.life -= dt;
      if (d.life <= 0) this.poopDrops.splice(i, 1);
    }
  };

  A1Scene3D.prototype._drawSolid = function (buf, count, vp, model, rgba, emissive) {
    const gl = this.gl;
    gl.useProgram(this.solidProg);
    gl.bindBuffer(gl.ARRAY_BUFFER, buf);
    const aPos = gl.getAttribLocation(this.solidProg, "aPos");
    const aNorm = gl.getAttribLocation(this.solidProg, "aNorm");
    gl.enableVertexAttribArray(aPos);
    gl.enableVertexAttribArray(aNorm);
    gl.vertexAttribPointer(aPos, 3, gl.FLOAT, false, 24, 0);
    gl.vertexAttribPointer(aNorm, 3, gl.FLOAT, false, 24, 12);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.solidProg, "uVP"), false, vp);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.solidProg, "uModel"), false, model);
    gl.uniform4f(gl.getUniformLocation(this.solidProg, "uColor"), rgba[0], rgba[1], rgba[2], rgba[3] !== undefined ? rgba[3] : 1.0);
    gl.uniform1f(gl.getUniformLocation(this.solidProg, "uEmissive"), emissive || 0.0);
    gl.drawArrays(gl.TRIANGLES, 0, count);
  };

  A1Scene3D.prototype._drawBox = function (vp, tx, ty, tz, sx, sy, sz, rgba, emissive) {
    this._drawSolid(this.cubeBuf, this.cubeVerts, vp, M4.trs(tx, ty, tz, sx, sy, sz), rgba, emissive);
  };

  A1Scene3D.prototype._drawLines = function (vp, model, data, count, mode) {
    const gl = this.gl;
    if (count <= 0) return;
    gl.useProgram(this.lineProg);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.dynLineBuf);
    gl.bufferData(gl.ARRAY_BUFFER, data, gl.DYNAMIC_DRAW);
    const aPos = gl.getAttribLocation(this.lineProg, "aPos");
    const aCol = gl.getAttribLocation(this.lineProg, "aColor");
    gl.enableVertexAttribArray(aPos);
    gl.enableVertexAttribArray(aCol);
    gl.vertexAttribPointer(aPos, 3, gl.FLOAT, false, 28, 0);
    gl.vertexAttribPointer(aCol, 4, gl.FLOAT, false, 28, 12);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.lineProg, "uVP"), false, vp);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.lineProg, "uModel"), false, model);
    gl.drawArrays(mode || gl.LINES, 0, count);
  };

  A1Scene3D.prototype.render = function () {
    const gl = this.gl;
    if (!gl) return;

    const dpr = Math.min(2, window.devicePixelRatio || 1);
    const w = Math.max(1, Math.floor(this.canvas.clientWidth * dpr));
    const h = Math.max(1, Math.floor(this.canvas.clientHeight * dpr));
    if (this.canvas.width !== w || this.canvas.height !== h) {
      this.canvas.width = w;
      this.canvas.height = h;
    }

    gl.viewport(0, 0, w, h);
    gl.enable(gl.DEPTH_TEST);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    gl.clearColor(0.082, 0.094, 0.114, 1.0);
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);

    const bx = this.printer.bed_x;
    const by = this.printer.bed_y;
    const mz = this.printer.max_z;
    const p = this.state.p || [bx * 0.5, by * 0.5, 10];
    const nozX = p[0];
    const bedY = p[1];
    const nozZ = p[2];

    // Vibration shake animation during M975 / M982.2
    let vibeX = 0, vibeY = 0;
    if (this.state.type === "vibe") {
      const f = this.clockMs * 0.08;
      vibeX = Math.sin(f) * 2.2;
      vibeY = Math.cos(f * 1.3) * 1.8;
    }

    // Follow nozzle camera mode
    if (this.camera.followNozzle) {
      this.camera.target[0] += (nozX - this.camera.target[0]) * 0.14;
      this.camera.target[1] += (0 - this.camera.target[1]) * 0.14;
      this.camera.target[2] += ((nozZ + 18) - this.camera.target[2]) * 0.14;
    }

    const cp = Math.cos(this.camera.pitch), sp = Math.sin(this.camera.pitch);
    const cy = Math.cos(this.camera.yaw), sy = Math.sin(this.camera.yaw);
    const eye = [
      this.camera.target[0] + this.camera.dist * cp * sy,
      this.camera.target[1] - this.camera.dist * cp * cy,
      this.camera.target[2] + this.camera.dist * sp
    ];

    const proj = M4.perspective(42 * Math.PI / 180, w / h, 4, 3000);
    const view = M4.lookAt(eye, this.camera.target, [0, 0, 1]);
    const vp = M4.multiply(proj, view);

    // Bedslinger transform: bed coordinate (x, y, z) maps to world (x, y - bedY, z).
    // That way bed-point (nozX, bedY, 0) sits directly under the nozzle at world (nozX, 0, 0)!
    const bedOffsetY = -bedY + vibeY;
    const bedModel = M4.translate(0, bedOffsetY, 0);

    // 1. Stationary Bambu Lab A1 Base & Dual Z-Pillar Gantry Frame
    if (this.layers.frame) {
      // Base chassis + Y-rail bed carriage track
      this._drawBox(vp, bx * 0.5, 0, -26, bx + 115, 290, 14, [0.18, 0.20, 0.23, 1]);
      this._drawBox(vp, bx * 0.5, 0, -17, 56, 275, 6, [0.30, 0.33, 0.38, 1]); // Y linear rail housing
      // Left & Right vertical Z-pillars (Bambu A1 iconic brushed silver-grey anodized aluminum)
      const pillarH = mz + 70;
      this._drawBox(vp, -62, 16, pillarH * 0.5 - 24, 22, 34, pillarH, [0.58, 0.61, 0.65, 1]);
      this._drawBox(vp, bx + 26, 16, pillarH * 0.5 - 24, 22, 34, pillarH, [0.58, 0.61, 0.65, 1]);
      // Top crossbar connecting the dual Z-pillars
      this._drawBox(vp, (bx - 36) * 0.5, 16, pillarH - 22, bx + 110, 32, 18, [0.54, 0.57, 0.62, 1]);
      // Side electronics / screen housing on right front
      this._drawBox(vp, bx + 44, -90, -14, 34, 62, 22, [0.14, 0.16, 0.19, 1]);
      this._drawBox(vp, bx + 45, -90, -2, 26, 48, 2, [0.0, 0.56, 0.52, 0.85], 0.5);
    }

    // 2. Sliding Heated Build Plate (moves along Y!)
    const bedRGB = bedThermalTint(this.state.bedTemp || 24);
    // Heated aluminum sub-bed + Textured PEI build plate
    this._drawBox(vp, bx * 0.5, by * 0.5 + bedOffsetY, -5.5, bx + 8, by + 12, 6, [0.24, 0.26, 0.30, 1]);
    this._drawBox(vp, bx * 0.5, by * 0.5 + bedOffsetY, -1.2, bx, by, 2.4, [bedRGB[0], bedRGB[1], bedRGB[2], 1]);
    // Front magnetic alignment notches on PEI plate
    this._drawBox(vp, 22, -4 + bedOffsetY, -1.0, 26, 8, 2.5, [0.35, 0.38, 0.42, 1]);
    this._drawBox(vp, bx - 22, -4 + bedOffsetY, -1.0, 26, 8, 2.5, [0.35, 0.38, 0.42, 1]);

    // Centimeter PEI grid rendered in bed-local coordinates
    gl.useProgram(this.lineProg);
    gl.bindBuffer(gl.ARRAY_BUFFER, this.gridBuf);
    const gPos = gl.getAttribLocation(this.lineProg, "aPos");
    const gCol = gl.getAttribLocation(this.lineProg, "aColor");
    gl.enableVertexAttribArray(gPos);
    gl.enableVertexAttribArray(gCol);
    gl.vertexAttribPointer(gPos, 3, gl.FLOAT, false, 28, 0);
    gl.vertexAttribPointer(gCol, 4, gl.FLOAT, false, 28, 12);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.lineProg, "uVP"), false, vp);
    gl.uniformMatrix4fv(gl.getUniformLocation(this.lineProg, "uModel"), false, bedModel);
    gl.drawArrays(gl.LINES, 0, this.gridVertCount);

    // 3. Physical A1 Hardware Zones (Rear Brush, Left Purge Wiper, Cutter Lever)
    if (this.layers.zones) {
      // Real Bambu Lab A1 rear silicone nozzle brush (X20..65, Y260..262.5) + rear steel wipe tab (X112..144, Y260..261)
      this._drawBox(vp, 42.5, by + 5.2 + bedOffsetY, 0.2, 50, 8.5, 2.2, [0.25, 0.27, 0.31, 1]);              // silicone brush mount
      this._drawBox(vp, 42.5, by + 5.2 + bedOffsetY, 1.5, 45, 5.5, 1.8, [0.88, 0.58, 0.14, 0.95], 0.25);     // silicone brush pad (X20..65)
      this._drawBox(vp, 128.0, by + 5.0 + bedOffsetY, 0.4, 32, 6.0, 2.0, [0.78, 0.82, 0.86, 1], 0.14);       // exposed steel scrub tab (X112..144)

      // Left Purge Wiper / Poop Kicker (mounted to X-gantry left side, moves in Z with gantry!)
      this._drawBox(vp, -34, 0, nozZ - 4, 34, 24, 5, [0.22, 0.24, 0.28, 1]);
      // Wiper paddle lip at X = -18
      this._drawBox(vp, -18, 0, nozZ + 1, 3.5, 18, 8, [0.85, 0.25, 0.85, 0.9], 0.3);
      // Poop chute funnel tray
      this._drawBox(vp, -40, 0, nozZ - 12, 18, 20, 10, [0.16, 0.18, 0.22, 1]);

      // Filament Cutter Lever actuation indicator at left endstop (X = -46)
      const cutterActuated = !!(this.state.segment && this.state.segment.cutterActive) || (nozX <= -41);
      const cutterCol = cutterActuated ? [1.0, 0.25, 0.55, 1.0] : [0.46, 0.49, 0.54, 1.0];
      this._drawBox(vp, -48, 0, nozZ + 14, 6, 14, 14, cutterCol, cutterActuated ? 0.75 : 0.05);
    }

    // 4. Moving X-Gantry Beam (raises/lowers along Z)
    const gantryZ = nozZ + 38;
    if (this.layers.frame) {
      this._drawBox(vp, (bx - 36) * 0.5, 16, gantryZ, bx + 98, 18, 24, [0.64, 0.67, 0.72, 1]);
      // Linear X rail strip on front of X-beam
      this._drawBox(vp, (bx - 36) * 0.5, 6.5, gantryZ, bx + 86, 4, 8, [0.82, 0.85, 0.90, 1]);
    }

    // 5. Toolhead Assembly (slides in X along gantry, at world Y = 0)
    const headX = nozX + vibeX;
    // Main extruder housing & cooling shroud
    this._drawBox(vp, headX, 2, nozZ + 30, 38, 34, 42, [0.20, 0.22, 0.26, 1]);
    // Front teal/grey Bambu A1 faceplate accent
    this._drawBox(vp, headX, -15.5, nozZ + 30, 32, 3, 36, [0.34, 0.37, 0.42, 1]);
    // AMS Lite 4-into-1 PTFE hub indicator on top of toolhead
    this._drawBox(vp, headX, 2, nozZ + 56, 16, 16, 10, [0.75, 0.78, 0.82, 1]);
    for (let tIdx = 0; tIdx < 4; tIdx++) {
      const ox = (tIdx - 1.5) * 3.8;
      const activeTube = (tIdx === 0);
      this._drawBox(vp, headX + ox, 2, nozZ + 66, 2.2, 2.2, 12,
        activeTube ? [0.0, 0.82, 0.74, 1] : [0.55, 0.58, 0.62, 0.85], activeTube ? 0.4 : 0);
    }

    // Spinning part cooling fan indicator on toolhead front
    const fanModelBase = M4.multiply(
      M4.translate(headX, -17.5, nozZ + 22),
      M4.rotateZ(this.fanAngle)
    );
    const fanColor = (this.state.fanPct > 0) ? [0.15, 0.85, 0.95, 0.95] : [0.42, 0.45, 0.50, 0.9];
    this._drawSolid(this.cubeBuf, this.cubeVerts, vp, M4.multiply(fanModelBase, M4.scale(18, 2, 3.2)), fanColor, this.state.fanPct > 0 ? 0.5 : 0);
    this._drawSolid(this.cubeBuf, this.cubeVerts, vp, M4.multiply(fanModelBase, M4.scale(3.2, 2, 18)), fanColor, this.state.fanPct > 0 ? 0.5 : 0);

    // Nozzle cone with live thermal emission color
    const nCol = nozzleThermalColor(this.state.nozzleTemp || 24);
    const nEmissive = Math.max(0, Math.min(0.85, ((this.state.nozzleTemp || 24) - 80) / 180));
    this._drawSolid(
      this.coneBuf, this.coneVerts, vp,
      M4.trs(headX, 0, nozZ, 9.5, 9.5, 11.5),
      [nCol[0], nCol[1], nCol[2], 1.0],
      nEmissive
    );

    // Growing filament poop blob at nozzle during left-zone purge + falling kicked poop particles
    if (this.poopBlobSize > 0.3) {
      const s = this.poopBlobSize;
      this._drawBox(vp, headX, 0, Math.max(0.5, nozZ - s * 0.6), s, s * 0.9, s * 1.1, [0.92, 0.32, 0.95, 1], 0.45);
    }
    for (let i = 0; i < this.poopDrops.length; i++) {
      const d = this.poopDrops[i];
      this._drawBox(vp, d.x, d.y, d.z, d.size * 0.85, d.size * 0.85, d.size * 0.85, [0.85, 0.25, 0.90, Math.min(1, d.life)], 0.35);
    }

    // Active probe beam indicator during G29 / G28 Z probe
    if (this.state.type === "probe") {
      const pulse = 0.65 + 0.35 * Math.sin(this.clockMs * 0.025);
      this._drawBox(vp, headX, 0, nozZ * 0.5, 2.2, 2.2, Math.max(1, nozZ), [0.22, 0.60, 1.0, pulse], 0.8);
    }

    // 6. Color-Coded 3D Path Trails (rendered in bed-local coordinates so they move WITH the sliding plate!)
    if (this.sim && this.sim.segments && this.sim.segments.length > 0) {
      const segs = this.sim.segments;
      const curIdx = this.state.segmentIndex;
      const curU = this.state.u !== undefined ? this.state.u : 1;
      const pulseErr = 0.55 + 0.45 * Math.sin(this.clockMs * 0.015);
      const lineVerts = [];
      const ribbonBoxes = [];

      const pushSegLine = function (a, b, col, alphaMul) {
        const al = (col[3] !== undefined ? col[3] : 1) * (alphaMul || 1);
        lineVerts.push(
          a[0], a[1], a[2] + 0.35, col[0], col[1], col[2], al,
          b[0], b[1], b[2] + 0.35, col[0], col[1], col[2], al
        );
      };

      for (let i = 0; i < segs.length; i++) {
        const s = segs[i];
        const isPast = (curIdx >= 0) && (i <= curIdx);
        if (!isPast && !this.layers.ghost) continue;
        if ((s.type === "travel" || s.type === "home") && !this.layers.travel && !this.errorSegIds.has(s.id)) continue;
        if (s.type === "probe" && !this.layers.probes) continue;

        const isErr = this.errorSegIds.has(s.id);
        const col = isErr ? SEG_COLORS.error : (SEG_COLORS[s.type] || SEG_COLORS.travel);
        let p1 = s.p1;
        if (i === curIdx) {
          p1 = [
            s.p0[0] + (s.p1[0] - s.p0[0]) * curU,
            s.p0[1] + (s.p1[1] - s.p0[1]) * curU,
            s.p0[2] + (s.p1[2] - s.p0[2]) * curU
          ];
        }

        const alphaMul = isErr ? pulseErr : (isPast ? 1.0 : 0.14);
        pushSegLine(s.p0, p1, col, alphaMul);

        // Thicker solid ribbon for extruded prime lines on the bed
        if (isPast && s.type === "extrude_prime" && Math.hypot(p1[0] - s.p0[0], p1[1] - s.p0[1]) > 0.5) {
          ribbonBoxes.push({ p0: s.p0, p1: p1, col: isErr ? SEG_COLORS.error : SEG_COLORS.extrude_prime });
        }
      }

      if (lineVerts.length > 0) {
        this._drawLines(vp, bedModel, new Float32Array(lineVerts), lineVerts.length / 7, gl.LINES);
      }

      // Draw extruded prime-line ribbons solidly on the moving PEI plate
      for (let r = 0; r < ribbonBoxes.length; r++) {
        const rb = ribbonBoxes[r];
        const mx = (rb.p0[0] + rb.p1[0]) * 0.5;
        const my = (rb.p0[1] + rb.p1[1]) * 0.5 + bedOffsetY;
        const mzPos = Math.max(0.45, (rb.p0[2] + rb.p1[2]) * 0.5);
        const dx = rb.p1[0] - rb.p0[0];
        const dy = rb.p1[1] - rb.p0[1];
        const len = Math.hypot(dx, dy);
        const ang = Math.atan2(dy, dx);
        const m = M4.multiply(
          M4.multiply(M4.translate(mx, my, mzPos), M4.rotateZ(ang)),
          M4.scale(len, 1.8, 0.85)
        );
        this._drawSolid(this.cubeBuf, this.cubeVerts, vp, m, rb.col, 0.45);
      }

      // Bed-probe mesh dots (move WITH heated bed!)
      if (this.layers.probes && this.sim.probePoints && this.sim.probePoints.length > 0) {
        const curT = this.state.t || 0;
        for (let k = 0; k < this.sim.probePoints.length; k++) {
          const pt = this.sim.probePoints[k];
          if (pt.t > curT && !this.layers.ghost) continue;
          const active = pt.t <= curT;
          const sz = active ? 3.8 : 2.2;
          const col = active ? [0.22, 0.62, 1.0, 0.95] : [0.22, 0.42, 0.72, 0.28];
          this._drawBox(vp, pt.x, pt.y + bedOffsetY, 0.8, sz, sz, 1.2, col, active ? 0.65 : 0.1);
        }
      }
    }
  };

  root.A1Scene3D = A1Scene3D;
  if (typeof module !== "undefined" && module.exports) {
    module.exports = A1Scene3D;
  }
})(typeof window !== "undefined" ? window : globalThis);
