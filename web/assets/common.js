import { decorate } from './icons.js'

export const $ = id => document.getElementById(id)
export const native = window.chrome?.webview
export const post = message => native?.postMessage(message)
export const windowAction = action => post({type: 'window', action})
export function setupWindow(role, receive) {
  decorate()
  document.body.classList.toggle('desktop', !!native)
  if (!native) return
  for (const button of document.querySelectorAll('[data-window]')) {
    button.onclick = () => windowAction(button.dataset.window)
  }
  for (const header of document.querySelectorAll('header')) {
    header.addEventListener('mousedown', event => {
      if (event.button !== 0 || event.target.closest('button,input,select')) return
      windowAction(event.detail === 2 && role === 'teacher' ? 'maximize' : 'drag')
    })
  }
  native.addEventListener('message', event => {
    const message = event.data
    if (message?.type === 'saved' && onSaved) onSaved(message)
    else if (message?.type) receive(message)
  })
  setInterval(() => post({type:'alive'}), 2000)
  post({type:'ready', role})
}

let onSaved
export function saveNative(config) {
  return new Promise((resolve, reject) => {
    if (!native || onSaved) return reject(new Error('暂时无法保存，请稍后重试'))
    const timer = setTimeout(() => onSaved?.({ok:false,error:'保存超时，请重试'}), 8000)
    onSaved = result => {
      clearTimeout(timer)
      onSaved = null
      if (result.ok) resolve()
      else reject(new Error(result.error || '保存失败'))
    }
    post({...config, type:'save'})
  })
}

let toastTimer
export function notify(text, error = false) {
  const bar = $('toast')
  clearTimeout(toastTimer)
  bar.textContent = text
  bar.classList.toggle('error', error)
  bar.hidden = false
  toastTimer = setTimeout(() => {bar.hidden = true}, error ? 5000 : 2800)
}

// Accept dotted-decimal RFC 1918/loopback IPv4 only. Never send an existing
// credential to an address edited in the settings dialog.
export function serverUrl(input, port = '') {
  const m = /^(?:https:\/\/)?(\d{1,3}(?:\.\d{1,3}){3})(?::(\d{1,5}))?\/?$/.exec(input.trim())
  const ipError = new Error('请输入校内 IPv4 地址，例如 192.168.1.100')
  if (!m || (port && m[2])) throw ipError
  const parts = m[1].split('.').map(Number)
  const [a,b] = parts
  if (parts.some(n => n > 255) || parts.join('.') !== m[1] ||
      !(a === 10 || a === 127 || (a === 172 && b >= 16 && b <= 31) || (a === 192 && b === 168))) {
    throw ipError
  }
  const p = port || m[2] || '443'
  if (!/^\d{1,5}$/.test(p) || +p < 1 || +p > 65535) throw new Error('端口范围为 1 到 65535')
  return 'https://' + m[1] + (+p === 443 ? '' : ':' + Number(p))
}

export async function request(origin, endpoint, body) {
  const url = serverUrl(origin) + endpoint
  const ctrl = new AbortController()
  const timer = setTimeout(() => ctrl.abort(), 10000)
  try {
    const response = await fetch(url, {
      ...(body ? {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify(body)} : {}),
      cache:'no-store', credentials:'omit', referrerPolicy:'no-referrer', redirect:'error', signal:ctrl.signal
    })
    const data = await response.json()
    if (!response.ok) throw new Error(data.error || '请求失败，请检查输入')
    return data
  } catch (e) {
    if (e instanceof TypeError || e instanceof SyntaxError || e.name === 'AbortError')
      throw new Error('无法连接服务器，请检查地址、网络和 HTTPS 证书')
    throw e
  } finally { clearTimeout(timer) }
}

// A reconnect is a new standby registration. Old callbacks cannot mutate a new session.
export class Link {
  constructor(role, message, lost) {
    Object.assign(this, {role,message,lost})
  }
  connect(cfg) {
    this.close()
    if (!cfg?.token || !cfg.room) return
    const url = serverUrl(cfg.server).replace('https:', 'wss:') + '/ws'
    const ws = this.ws = new WebSocket(url)
    let last = Date.now()
    const drop = () => {
      if (this.ws !== ws) return
      this.close()
      if (cfg.autoReconnect !== false) this.retry = setTimeout(() => this.connect(cfg), 2500)
      this.lost()
    }
    this.drop = drop
    this.timer = setInterval(() => {
      if (Date.now() - last >= 15000) drop()
      else if (this.ready) this.send({type:'heartbeat'})
    }, 5000)
    ws.onopen = () => {
      if (this.ws === ws) this.send({type:'hello', role:this.role, room:cfg.room, token:cfg.token})
    }
    ws.onmessage = event => {
      if (this.ws !== ws) return
      let msg
      try { msg = JSON.parse(event.data) } catch { drop(); return }
      if (!msg?.type) return drop()
      last = Date.now()
      if (msg.type === 'welcome') this.ready = true
      if (msg.type !== 'heartbeat' && (this.ready || msg.type === 'error')) this.message(msg)
    }
    ws.onclose = ws.onerror = drop
  }
  send(message) {
    if (this.ws?.readyState !== WebSocket.OPEN) return false
    try {
      this.ws.send(JSON.stringify(message))
      return true
    } catch { return false }
  }
  close() {
    clearTimeout(this.retry)
    clearInterval(this.timer)
    const old = this.ws
    this.ws = null
    this.ready = false
    this.drop = null
    old?.close()
  }
}

export function micOptions(deviceId) {
  return {
    echoCancellation:true, noiseSuppression:true, autoGainControl:true,
    ...(deviceId ? {deviceId:{exact:deviceId}} : {})
  }
}

export function stopMedia(stream) {
  stream?.getTracks().forEach(track => track.stop())
}

export async function setSpeaker(el, deviceId) {
  if (el.setSinkId && (el.sinkId || deviceId)) await el.setSinkId(deviceId || '')
  else if (!el.setSinkId && deviceId) throw new Error('此设备无法切换扬声器')
}

// enumerateDevices can wait for a hidden WebView to regain visibility.
// Populate the saved value immediately and ignore stale enumeration results.
const enumerations = new WeakMap()
export async function listDevices(selected, kinds) {
  const request = {}
  function populate([id,kind,label,key],devices) {
    const el = $(id)
    if (devices && enumerations.get(el) !== request) return
    const value = devices ? el.value : selected[key]
    enumerations.set(el,request)
    const options = [new Option('系统默认' + label, '')]
    for (const d of devices || []) {
      if (d.kind === kind && d.deviceId && !['default','communications'].includes(d.deviceId))
        options.push(new Option(d.label || label + ' ' + options.length, d.deviceId))
    }
    if (value && !options.some(o => o.value === value))
      options.push(new Option('已选' + label + '（待识别）', value))
    el.replaceChildren(...options)
    el.value = value || ''
  }
  for (const kind of kinds) populate(kind)
  let devices
  try { devices = await navigator.mediaDevices.enumerateDevices() } catch { return }
  for (const kind of kinds) populate(kind,devices)
}

export function deviceError(error) {
  return ({
    NotAllowedError:'未获设备权限，请检查系统和应用授权',
    NotReadableError:'设备可能正被其他应用占用',
    OverconstrainedError:'所选设备或画质不可用，请检查设置',
    NotFoundError:'找不到设备，请检查连接',
    AbortError:'设备启动中断'
  })[error.name] || '无法使用音视频设备'
}

// Each call owns its peer, streams, early ICE queue and timeout. Never hold
// onto a previous request's devices or change a replacement session.
export class Call {
  constructor(link, start, remote, {connected, failed, playbackError}) {
    this.id = start.sessionId
    this.mode = start.mode
    this.link = link
    this.remote = remote
    this.incoming = new MediaStream()
    this.local = new MediaStream()
    this.pending = []
    this.pc = new RTCPeerConnection({iceServers:start.iceServers || []})
    this.timer = setTimeout(() => failed('连接超时，请检查网络和中转服务'), 20000)
    this.pc.onicecandidate = ({candidate}) => {
      if (candidate) this.signal('ice', {candidate:candidate.toJSON()})
    }
    this.pc.ontrack = ({track}) => {
      if (this.closed) { track.stop(); return }
      track.onended = () => { if (!this.closed) failed('音视频传输已结束') }
      this.incoming.addTrack(track)
      if (remote.srcObject !== this.incoming) remote.srcObject = this.incoming
      remote.play().catch(e => {
        if (!this.closed && e.name !== 'AbortError') playbackError()
      })
    }
    this.pc.onconnectionstatechange = () => {
      if (this.closed) return
      switch (this.pc.connectionState) {
        case 'connected': clearTimeout(this.timer); connected(); break
        case 'failed':
        case 'disconnected':
        case 'closed': failed('音视频连接已中断'); break
      }
    }
  }
  signal(type, data = {}) {
    if (!this.closed && !this.link.send({type,sessionId:this.id,...data})) this.link.drop?.()
  }
  async ice(candidate) {
    if (!this.pc.remoteDescription) {
      if (this.pending.length >= 128) throw new Error('连接信息过多')
      this.pending.push(candidate)
    } else await this.pc.addIceCandidate(candidate)
  }
  async readSdp({type,sdp}) {
    await this.pc.setRemoteDescription({type,sdp})
    for (const candidate of this.pending.splice(0)) {
      if (!this.closed) await this.pc.addIceCandidate(candidate)
    }
  }
  async sendSdp() {
    if (this.closed) return
    await this.pc.setLocalDescription()
    if (!this.closed) {
      const {type, sdp} = this.pc.localDescription
      this.signal(type,{sdp})
    }
  }
  close(inform = true, reason = '') {
    if (this.closed) return
    this.closed = true
    clearTimeout(this.timer)
    stopMedia(this.local)
    stopMedia(this.incoming)
    this.pc.close()
    this.remote.pause()
    this.remote.srcObject = null
    if (inform && !this.link.send({type:'hangup',sessionId:this.id,reason})) this.link.drop?.()
  }
}

