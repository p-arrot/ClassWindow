import { $, Link, Call, native, setupWindow, windowAction, saveNative, serverUrl,
  request, notify, listDevices, setSpeaker, micOptions, stopMedia, deviceError } from './common.js'
import { icon } from './icons.js'

const pages = ['loginPage', 'settingsPage', 'idle', 'voice', 'live']
const player = $('remoteVideo')
const link = new Link('teacher', receive, () => {
  end(false)
  showStatus(false)
})
const kinds = [['teacherMic','audioinput','麦克风','micId'],['teacherSpeaker','audiooutput','扬声器','speakerId']]
let config = {}
let call, pending, requestTimeout, durationTimer
let micRequest, pressedPointer, voiceWanted = false
let online = false, busy = false, volume = 65, lastVolume = 65

function show(name) {
  for (const page of pages) $(page).hidden = name !== page
  document.body.dataset.page = name
  $('brand').textContent = name === 'settingsPage' ? '教师端设置' : '班级电子窗口'
  $('liveInfo').hidden = name !== 'live'
  $('settings').hidden = !['idle','live'].includes(name)
  $('captionSep').hidden = $('settings').hidden
  $('settings').disabled = name !== 'idle'
  if (name === 'loginPage') {
    $('server').readOnly = !native
    $('server').value = native ? (config.server || '').replace('https://','') : location.host
    $('username').value = config.username || 'teacher'
    $('password').value = ''
    $('remember').checked = !!config.remember
  }
  if (name === 'idle') {
    for (const id of ['room-name','title-room','audioRoom']) {
      $(id).textContent = config.room + ' 教室'
      $(id).title = $(id).textContent
    }
    $('server-ip').textContent = config.server.replace('https://','')
  }
}
function showStatus(isOnline, isBusy = false) {
  online = isOnline
  busy = isBusy
  const ready = !!link.ready
  const available = ready && online && !busy
  document.body.classList.toggle('registered', ready)
  $('roomPill').classList.toggle('available',available)
  $('server-status').textContent = ready ? '服务器已连接' : '正在连接服务器'
  $('room-online-text').textContent = busy ? '使用中' : available ? '在线' : '离线'
  $('view').disabled = $('audio').disabled = !available || !!pending || !!call
  $('deviceState').textContent = !ready ? '正在获取教室状态' :
    !online ? '暂时无法连接教室' : busy ? '教室正在通话' : '摄像头和麦克风未开启'
}
function register() {
  show('idle')
  link.connect(config)
  showStatus(false)
}
function persist(cfg) {
  const saved = {...cfg,token:cfg.remember ? cfg.token : ''}
  if (native) return saveNative(saved)
  localStorage.setItem('teacher', JSON.stringify(saved))
}
function init(cfg) {
  try {
    config = {...cfg, server:serverUrl(native ? cfg.server || '' : location.origin)}
    if (config.token && config.room && (native || config.server === cfg.server)) return register()
  } catch {
    config = {}
  }
  show('loginPage')
}
$('loginForm').onsubmit = async event => {
  event.preventDefault()
  if ($('login').disabled) return
  $('login').disabled = true
  $('login').textContent = '正在登录…'
  try {
    const server = serverUrl(native ? $('server').value : location.origin)
    const username = $('username').value.trim()
    const result = await request(server, '/api/login', {username, password:$('password').value})
    if (!result.token || !result.room) throw new Error('登录响应不完整')
    config = {...config, server, username, token:result.token, room:result.room,
      remember:$('remember').checked, autoReconnect:true}
    $('password').value = ''
    try { await persist(config) } catch { notify('本次登录有效，未能保存登录状态',true) }
    register()
  } catch (error) {
    notify(error.message,true)
  } finally {
    $('login').disabled = false
    $('login').textContent = '登录'
  }
}
function signOut(nextServer = config.server, expire = true) {
  end()
  link.close()
  if (expire && config.token) request(config.server, '/api/logout',{token:config.token}).catch(() => {
    notify('已从本机退出，服务器暂时无法注销令牌',true)
  })
  config = {...config,server:nextServer,token:''}
  show('loginPage')
  Promise.resolve().then(() => persist(config)).catch(() => notify('保存退出状态失败',true))
}
$('logout').onclick = () => signOut()
$('settings').onclick = () => {
  if (call || pending) return
  $('teacherServer').value = config.server.replace('https://','')
  $('teacherServer').readOnly = !native
  show('settingsPage')
  listDevices(config, kinds)
}
$('teacherForm').onsubmit = async event => {
  event.preventDefault()
  if ($('teacherSave').disabled) return
  $('teacherSave').disabled = true
  $('logout').disabled = true
  try {
    const server = serverUrl($('teacherServer').value)
    if (server !== config.server) return signOut(server)
    const previous = config
    const updated = {...config, micId:$('teacherMic').value, speakerId:$('teacherSpeaker').value}
    await persist(updated)
    if (previous !== config) return
    config = updated
    show('idle')
  } catch (error) {
    notify(error.message,true)
  } finally { $('teacherSave').disabled = $('logout').disabled = false }
}
$('cancel').onclick = () => show('idle')
$('close').onclick = () => {
  if (document.body.dataset.page === 'settingsPage') return show('idle')
  end()
  windowAction('close')
}

function receive(msg) {
  switch (msg.type) {
    case 'welcome':
    case 'status': showStatus(msg.online,msg.busy); break
    case 'error':
      notify(msg.error || '连接请求失败',true)
      if (msg.code === 'auth') return signOut(config.server,false)
      if (pending) end(false)
      break
    case 'start':
      // Never accept an incoming or replayed start on the teacher side.
      if (!pending || pending !== msg.mode || !msg.sessionId || call) {
        link.send({type:'hangup',sessionId:msg.sessionId})
        return
      }
      start(msg)
      break
    case 'hangup':
      if (call && msg.sessionId === call.id) {
        end(false)
        if (msg.reason) notify(msg.reason)
      }
      break
    case 'answer':
    case 'ice': {
      const current = call
      if (!current || msg.sessionId !== current.id) return
      const result = msg.type === 'ice' ? current.ice(msg.candidate) : current.readSdp(msg)
      result.catch(() => fail(current,'音视频协商失败'))
    }
  }
}

function begin(mode) {
  if (call || pending || !online || busy || !link.ready) return
  if (!link.send({type:'teacher_call',mode})) return link.drop?.()
  pending = mode
  voiceWanted = mode === 'audio'
  showStatus(online,busy)
  $('settings').disabled = true
  $('liveState').textContent = $('audioState').textContent = '连接中…'
  $('duration').textContent = '00:00'
  $('quality').value = '720'
  show(mode === 'audio' ? 'voice' : 'live')
  updateMic()
  requestTimeout = setTimeout(() => {
    notify('连接超时，请重试',true)
    link.drop?.()
  }, 10000)
}

async function start(msg) {
  clearTimeout(requestTimeout)
  let current
  try {
    current = new Call(link,msg,player,{
      connected:() => {
        if (call !== current || current.live) return
        document.body.classList.add('connected')
        current.live = true
        $('liveState').textContent = '已连接'
        $('audioState').textContent = '语音通话中'
        const started = Date.now()
        durationTimer = setInterval(() => {
          const seconds = Math.floor((Date.now() - started) / 1000)
          $('duration').textContent = [Math.floor(seconds/60),seconds%60].map(n=>String(n).padStart(2,'0')).join(':')
        }, 1000)
        updateMic()
        if (voiceWanted && !document.hidden) requestMic('duplex')
        if (current.mode === 'view' && $('quality').value !== '720') $('quality').onchange()
      },
      failed:reason => fail(current,reason),
      playbackError:() => { if (call === current) $('play').hidden = false }
    })
    call = current
    pending = null
    if (msg.mode === 'view') current.pc.addTransceiver('video',{direction:'recvonly'})
    // Negotiate an upstream sender WITHOUT acquiring the microphone.
    current.sender = current.pc.addTransceiver('audio',{direction:'sendrecv'}).sender
    try { await setSpeaker(player,config.speakerId) }
    catch { return fail(current,'所选扬声器不可用，请检查教师端设置') }
    await current.sendSdp()
  } catch {
    if (!current) {
      link.send({type:'hangup',sessionId:msg.sessionId})
      notify('此设备暂时无法建立音视频连接',true)
      return end(false)
    }
    fail(current,'无法建立音视频连接')
  }
}

function fail(current, reason) {
  if (current !== call) return
  notify(reason,true)
  end()
}
function end(inform = true) {
  if (!pending && !call) return
  clearTimeout(requestTimeout)
  clearInterval(durationTimer)
  stopMic()
  const prev = call
  pending = call = null
  prev?.close(inform)
  if (!prev && inform) link.drop?.()
  if (document.fullscreenElement) document.exitFullscreen().catch(()=>{})
  document.body.classList.remove('connected')
  $('play').hidden = true
  show('idle')
  showStatus(online,busy)
}
$('view').onclick = () => begin('view')
$('audio').onclick = () => begin('audio')
$('hangup').onclick = $('audioHangup').onclick = () => end()
$('quality').onchange = () => call?.signal('quality',{quality:$('quality').value})
$('play').onclick = () => player.play().then(() => { $('play').hidden = true })
  .catch(() => notify('播放失败，请检查扬声器',true))
function fullscreen() {
  if (document.fullscreenElement) document.exitFullscreen().catch(()=>{})
  else if (!document.fullscreenEnabled) notify('此窗口暂时无法全屏',true)
  else $('live').requestFullscreen().catch(() => notify('此窗口暂时无法全屏',true))
}
$('fullscreen').onclick = player.ondblclick = fullscreen
document.onfullscreenchange = () => {
  const full = !!document.fullscreenElement
  windowAction(full ? 'fullscreen' : 'restore')
  icon($('fullscreen'),full ? 'collapse' : 'expand')
  $('fullscreen').title = full ? '退出全屏' : '全屏'
}

function adjust(value) {
  volume = Number(value)
  if (volume) lastVolume = volume
  player.volume = volume / 100
  player.muted = volume === 0
  for (const id of ['volume','audioVolume']) $(id).value = volume
  for (const id of ['mute','audioMute']) {
    icon($(id),volume ? 'speaker' : 'silent')
    $(id).title = volume ? '静音' : '取消静音'
    $(id).setAttribute('aria-label',$(id).title)
  }
}
$('volume').oninput = $('audioVolume').oninput = event => adjust(event.target.value)
$('mute').onclick = $('audioMute').onclick = () => adjust(volume ? 0 : lastVolume)

// Focus loss, cancellation and pointer release clear the request *before*
// waiting for any browser permission prompt. Stale grants are stopped at once.
function updateMic() {
  const ptt = micRequest?.mode === 'ptt', duplex = micRequest?.mode === 'duplex'
  const live = !!call?.live
  $('ptt').disabled = !live || duplex
  $('audioMic').disabled = !live
  $('duplex').disabled = !live || ptt
  $('ptt').classList.toggle('active',ptt)
  $('duplex').classList.toggle('active',duplex)
  $('pttText').textContent = !ptt ? '按住喊话' : micRequest.track ? '正在喊话' : '正在开麦'
  $('duplexText').textContent = duplex ? '停止通话' : '持续通话'
  $('audioMicText').textContent = duplex ? '麦克风静音' : '开启麦克风'
  icon($('audioMic').firstElementChild,duplex ? 'mic' : 'muted')
}
async function requestMic(mode) {
  if (micRequest || !call?.live || document.hidden) return
  const current = call
  const req = {mode}
  micRequest = req
  updateMic()
  try {
    const stream = await navigator.mediaDevices.getUserMedia({audio:micOptions(config.micId)})
    if (micRequest !== req || current !== call || document.hidden) {
      stopMedia(stream)
      if (micRequest === req) stopMic()
      return
    }
    const track = req.track = stream.getAudioTracks()[0]
    current.local.addTrack(track)
    track.onended = () => {
      if (micRequest === req) { stopMic(); notify('教师麦克风已断开',true) }
    }
    await current.sender.replaceTrack(track)
    updateMic()
  } catch (e) {
    if (micRequest === req) { stopMic(); notify(deviceError(e),true) }
  }
}
function stopMic() {
  voiceWanted = false
  pressedPointer = null
  const track = micRequest?.track
  micRequest = null
  if (track) {
    track.enabled = false
    track.stop()
    call?.local.removeTrack(track)
    call?.sender.replaceTrack(null).catch(()=>{})
  }
  updateMic()
}
$('duplex').onclick = $('audioMic').onclick = () => micRequest ? stopMic() : requestMic('duplex')
$('ptt').onpointerdown = event => {
  if (event.button !== 0 || micRequest || !event.isPrimary) return
  event.preventDefault()
  pressedPointer = event.pointerId
  $('ptt').setPointerCapture(event.pointerId)
  requestMic('ptt')
}
$('ptt').oncontextmenu = event => event.preventDefault()
for (const type of ['pointerup','pointercancel','lostpointercapture']) {
  $('ptt').addEventListener(type,event => {
    if (event.pointerId === pressedPointer && micRequest?.mode === 'ptt') stopMic()
  })
}
window.addEventListener('keydown', event => {
  if (event.code !== 'Space' || event.target.closest('input,select') || call?.mode !== 'view') return
  event.preventDefault()
  if (!event.repeat) requestMic('ptt')
})
window.addEventListener('keyup', event => {
  if (event.code === 'Space' && micRequest?.mode === 'ptt') stopMic()
})
window.addEventListener('blur',stopMic)
document.addEventListener('visibilitychange', () => { if (document.hidden) stopMic() })
window.addEventListener('pagehide', () => { end(); link.close() })
window.addEventListener('pageshow', event => { if (event.persisted && config.token) register() })
window.addEventListener('offline', () => link.drop?.())

setupWindow('teacher', msg => {
  if (msg.type === 'config') init(msg)
  if (msg.type === 'blur') stopMic()
  if (msg.type === 'hangup' || msg.type === 'lock') end()
})
adjust(volume)
if (!native) {
  let stored
  try { stored = JSON.parse(localStorage.getItem('teacher')) } catch {}
  init(stored || {})
}

