import { $, Link, Call, native, setupWindow, post, windowAction, saveNative,
  serverUrl, request, notify, listDevices, setSpeaker, micOptions, stopMedia, deviceError
} from '../assets/common.js'

const kinds = [
  ['camera','videoinput','摄像头','cameraId'],
  ['mic','audioinput','麦克风','micId'],
  ['speaker','audiooutput','扬声器','speakerId']
]
const buttons = {camera:$('testCamera'), mic:$('testMic'), speaker:$('testSpeaker')}
const link = new Link('classroom', receive, () => {
  finish(false)
  status(false)
})
let config = {}, call, test, strip, locked = false
const paired = () => !!(native && config.authorized === true && config.setupComplete === true &&
  config.room && config.token && config.server)
const status = online => post({type:'status',online})

function register() {
  finish()
  link.close()
  status(false)
  if (paired() && !locked && $('pairForm').hidden) link.connect(config)
}

// A visible native strip is a prerequisite for every camera/mic request,
// including tests. Acknowledgements are scoped to this one operation.
function showStrip(owner,displayName,video,audio) {
  if (!paired() || locked || strip) throw new Error('无法显示设备状态，请重新连接')
  strip = owner
  owner.visible = new Promise(resolve => {
    owner.shown = resolve
    owner.ackTimer = setTimeout(() => resolve(false), 3000)
  })
  post({type:'show',id:owner.id,displayName,video,audio,test:owner === test})
}
function hideStrip(owner) {
  if (strip !== owner) return
  clearTimeout(owner.ackTimer)
  owner.shown(false)
  // A pending getUserMedia cannot be cancelled. Keep the strip visible
  // until it resolves, and immediately discard any late grant.
  if (owner.opening) return
  strip = null
  post({type:'hide',id:owner.id})
}
async function capture(owner,constraints) {
  if (!await owner.visible || strip !== owner || locked || !paired()) {
    throw new Error('教室端无法显示设备状态，已取消连接')
  }
  owner.opening = true
  try {
    const media = await navigator.mediaDevices.getUserMedia(constraints)
    if (owner !== call && owner !== test) {
      stopMedia(media)
      return null
    }
    // Transfer ownership before returning so a hangup at the next await
    // can always stop these tracks before it hides the indicator.
    if (owner === call) owner.local = media
    else owner.stream = media
    return media
  } catch (error) {
    throw new Error(deviceError(error))
  } finally {
    owner.opening = false
    if (owner !== call && owner !== test) hideStrip(owner)
  }
}
function videoOptions(quality, deviceId) {
  const height = ({'360':360,'720':720,'1080':1080})[quality] || 720
  return {
    width:{ideal:height * 16 / 9}, height:{ideal:height},
    frameRate:{ideal:20,max:30}, ...(deviceId ? {deviceId:{exact:deviceId}} : {})
  }
}

function finish(inform = true, reason = '') {
  if (!call) return
  const prev = call
  call = null
  prev.close(inform,reason)
  hideStrip(prev)
}
function fail(current, reason) {
  if (call === current) finish(true,reason)
}
function start(msg) {
  if (!msg.sessionId || !paired() || locked || !link.ready || strip || test || call ||
      !['audio','view'].includes(msg.mode)) {
    link.send({type:'hangup',sessionId:msg.sessionId,reason:'教室端暂不可用，请稍后重试'})
    return
  }
  try {
    const current = new Call(link,msg,$('remoteAudio'),{
      connected:() => {},
      failed:reason => fail(current,reason),
      playbackError:() => fail(current,'教室端无法播放声音，请检查扬声器')
    })
    call = current
    showStrip(current,msg.displayName || '教师',msg.mode === 'view',true)
    current.visible.then(ok => {
      if (!ok) fail(current,'教室端未能显示设备状态，已取消连接')
    })
  } catch {
    if (call) finish(true,'教室端无法建立连接')
    else link.send({type:'hangup',sessionId:msg.sessionId,reason:'教室端无法建立连接'})
  }
}
async function answer(current,msg) {
  if (current.offered) return
  current.offered = true
  if (!await current.visible || current !== call) return
  try { await setSpeaker(current.remote,config.speakerId) }
  catch { return fail(current,'教室端扬声器不可用，请检查设置') }
  if (current !== call) return
  await current.readSdp(msg)
  if (current !== call) return
  const view = current.mode === 'view'
  let stream
  try {
    stream = await capture(current,{
      audio:micOptions(config.micId), video:view && videoOptions(current.quality,config.cameraId)
    })
  } catch (e) { return fail(current,e.message) }
  if (!stream || current !== call) return stopMedia(stream)
  for (const track of stream.getTracks()) {
    track.onended = () => fail(current,'教室端设备已断开')
    current.pc.addTrack(track,stream)
  }
  await current.sendSdp()
  if (current === call && current.quality) adjustQuality(current,current.quality)
}
function adjustQuality(current,quality) {
  if (current.mode !== 'view' || !['auto','360','720','1080'].includes(quality)) return
  current.quality = quality
  current.local.getVideoTracks()[0]?.applyConstraints(videoOptions(quality,config.cameraId))
    .catch(() => notify('无法应用所选画质',true))
}
function receive(msg) {
  if (msg.type === 'welcome') return status(true)
  if (msg.type === 'error') {
    if (msg.code === 'auth') {
      finish(false)
      stopTest()
      link.close()
      status(false)
      config = {...config,token:'',authorized:false,setupComplete:false}
      render()
      windowAction('settings')
    }
    notify(msg.error || '连接失败',true)
    return
  }
  if (msg.type === 'start') return start(msg)
  const current = call
  if (!current || msg.sessionId !== current.id) return
  const failed = () => fail(current,'音视频协商失败')
  if (msg.type === 'offer') answer(current,msg).catch(failed)
  if (msg.type === 'ice') current.ice(msg.candidate).catch(failed)
  if (msg.type === 'hangup') finish(false)
  if (msg.type === 'quality') adjustQuality(current,msg.quality)
}

function devices() {
  return {cameraId:$('camera').value,micId:$('mic').value,speakerId:$('speaker').value}
}
function render(cfg = config, pairing = !paired()) {
  $('title').textContent = pairing ? '教室端配对' : '教室端设置'
  $('pairForm').hidden = !pairing
  $('settingsForm').hidden = pairing
  const address = cfg.server ? new URL(cfg.server) : null
  $(pairing ? 'pairIp' : 'address').value = address?.hostname || ''
  $(pairing ? 'pairPort' : 'port').value = address?.port || '443'
  $(pairing ? 'pairRoom' : 'room').value = cfg.room || ''
  $('pairCode').value = ''
  $('consent').checked = false
  if (!pairing) {
    $('autoStart').checked = cfg.autoStart !== false
    $('autoReconnect').checked = cfg.autoReconnect !== false
    listDevices(cfg,kinds)
  }
}
$('pairForm').onsubmit = async event => {
  event.preventDefault()
  if (!native || locked || !$('consent').checked || $('pairSave').disabled) return
  $('pairSave').disabled = true
  try {
    const server = serverUrl($('pairIp').value,$('pairPort').value)
    const room = $('pairRoom').value.trim()
    const pairCode = $('pairCode').value.trim().toLowerCase()
    if (!room || !/^[0-9a-f]{12}$/.test(pairCode)) throw new Error('请检查门牌号和配对码')
    const result = await request(server,'/api/pair',{room,pairCode,deviceName:'西沃白板'})
    $('pairCode').value = ''
    if (!result.token || result.room !== room) throw new Error('配对响应不完整')
    const next = {server,room,token:result.token,authorized:true,setupComplete:true,
      cameraId:config.cameraId || '',micId:config.micId || '',speakerId:config.speakerId || '',
      autoStart:config.autoStart !== false,autoReconnect:config.autoReconnect !== false}
    await saveNative(next)
    config = next
    render()
    register()
    notify('配对成功，请确认设备设置')
  } catch (e) { notify(e.message,true) }
  finally { $('pairSave').disabled = false }
}
$('check').onclick = async () => {
  $('check').disabled = true
  try {
    const result = await request(serverUrl($('address').value,$('port').value),'/healthz')
    if (!result.ok) throw new Error('服务器响应异常')
    notify('服务器连接正常')
  } catch (e) { notify(e.message,true) }
  finally { $('check').disabled = false }
}
$('settingsForm').onsubmit = async event => {
  event.preventDefault()
  if ($('classSave').disabled || !paired() || locked) return
  stopTest()
  $('classSave').disabled = true
  try {
    const server = serverUrl($('address').value,$('port').value)
    const room = $('room').value.trim()
    if (!room) throw new Error('请填写教室门牌号')
    if (server !== config.server || room !== config.room) {
      registerOffline()
      render({server,room},true)
      notify('地址或门牌号已变更，请重新配对')
      return
    }
    const next = {...config,...devices(),autoStart:$('autoStart').checked,autoReconnect:$('autoReconnect').checked}
    await saveNative(next)
    // Link holds this same object for reconnects. A device or startup
    // preference change must not drop an active call.
    Object.assign(config,next)
    if (!link.ready) register()
    windowAction('close')
  } catch (e) { notify(e.message,true) }
  finally { $('classSave').disabled = false }
}
function cancel() {
  stopTest()
  $('pairCode').value = ''
  $('consent').checked = false
  if (paired() && !$('pairForm').hidden && !link.ws) {
    render()
    register()
  }
}
$('cancel').onclick = $('close').onclick = () => {
  cancel()
  windowAction('close')
}

function stopTest() {
  if (!test) return
  const prev = test
  test = null
  clearTimeout(prev.timer)
  cancelAnimationFrame(prev.frame)
  stopMedia(prev.stream)
  prev.context?.close().catch(()=>{})
  $('preview').srcObject = null
  $('test').hidden = $('meter').hidden = $('preview').hidden = true
  buttons[prev.device].textContent = '测试'
  buttons[prev.device].classList.remove('testing')
  hideStrip(prev)
}
async function runTest(device) {
  if (!paired() || locked || !Object.hasOwn(buttons,device)) return
  if (test?.device === device) return stopTest()
  stopTest()
  if (call || strip) return notify('设备正在使用中，请稍后再试',true)
  const current = test = {device,id:'test-' + crypto.randomUUID()}
  buttons[device].textContent = '停止'
  buttons[device].classList.add('testing')
  $('test').hidden = false
  $('testLabel').textContent = '设备启动中…'
  current.timer = setTimeout(stopTest,15000)
  try {
    const selected = devices()
    if (device === 'speaker') {
      const ctx = current.context = new AudioContext()
      if (selected.speakerId) await ctx.setSinkId(selected.speakerId)
      await ctx.resume()
      if (current !== test) return
      $('testLabel').textContent = '正在播放测试音'
      const tone = ctx.createOscillator(), gain = ctx.createGain()
      gain.gain.value = 0.1
      tone.connect(gain).connect(ctx.destination)
      tone.onended = () => { if (current === test) stopTest() }
      tone.start()
      tone.stop(ctx.currentTime + 1)
      return
    }
    const camera = device === 'camera'
    showStrip(current,'本机设备测试',camera,!camera)
    const stream = await capture(current,{
      video:camera && videoOptions('360',selected.cameraId), audio:!camera && micOptions(selected.micId)
    })
    if (!stream || current !== test) return stopMedia(stream)
    stream.getTracks()[0].onended = () => { if (current === test) stopTest() }
    listDevices(selected,kinds)
    if (camera) {
      $('testLabel').textContent = '摄像头预览'
      $('preview').hidden = false
      $('preview').srcObject = stream
      await $('preview').play()
    } else {
      $('testLabel').textContent = '请对麦克风说话'
      $('meter').hidden = false
      const ctx = current.context = new AudioContext()
      const analyser = ctx.createAnalyser()
      ctx.createMediaStreamSource(stream).connect(analyser)
      const data = new Float32Array(analyser.fftSize)
      const meter = () => {
        if (current !== test) return
        analyser.getFloatTimeDomainData(data)
        $('meter').value = Math.max(...data.map(Math.abs))
        current.frame = requestAnimationFrame(meter)
      }
      await ctx.resume()
      meter()
    }
  } catch (e) {
    if (current !== test) return
    stopTest()
    notify(e.name === 'Error' ? e.message : deviceError(e),true)
  }
}
for (const [device,button] of Object.entries(buttons)) button.onclick = () => runTest(device)
function registerOffline() {
  finish()
  stopTest()
  link.close()
  status(false)
}
setupWindow('classroom',msg => {
  switch (msg.type) {
    case 'config':
      registerOffline()
      config = msg
      try {
        if (config.server) config.server = serverUrl(config.server)
      } catch { config = {} }
      render()
      if (paired()) register()
      else windowAction('settings')
      break
    case 'shown':
      if (strip && strip.id === msg.id) {
        clearTimeout(strip.ackTimer)
        strip.shown(true)
      }
      break
    case 'hangup':
      finish()
      stopTest()
      break
    case 'lock':
      locked = true
      registerOffline()
      break
    case 'unlock':
      locked = false
      register()
      break
    case 'settings':
      if (!$('pairForm').hidden && paired()) cancel()
      else render()
      break
    case 'cancel': cancel(); break
    case 'reconnect': register(); break
    case 'startup':
      config.autoStart = $('autoStart').checked = msg.enabled === true
      break
    case 'test': runTest(msg.device); break
  }
})
window.addEventListener('pagehide',registerOffline)
window.addEventListener('offline',() => link.drop?.())
if (!native) notify('请在教室端应用内进行配对和设备测试',true)
