"""Exercise real signalling, RTCPeerConnections and media in isolated Chromium.
Only the native window bridge and physical media devices are simulated.
"""
from pathlib import Path
from contextlib import ExitStack
import argparse
import tempfile
import time
from urllib.parse import urlsplit
from playwright.sync_api import sync_playwright
from control import TestServer, WEB, ROOM, ROOM_ORIGIN

OBSERVE = """
window.tracks = []
window.active = () => tracks.filter(t => t.readyState === 'live').map(t => t.kind).sort().join()
const gum = navigator.mediaDevices.getUserMedia.bind(navigator.mediaDevices)
navigator.mediaDevices.getUserMedia = async c => {
  if (location.origin === 'https://room.classwindow.local' && !window.strip)
    window.violation = true
  const s = await gum(c)
  tracks.push(...s.getTracks())
  return s
}
const NativePC = window.RTCPeerConnection
window.RTCPeerConnection = class extends NativePC {
  constructor(cfg) {
    super({...cfg, iceTransportPolicy: POLICY})
    window.peer = this
  }
}
window.audioReceived = async () => Array.from((await peer.getStats()).values()).some(
  s => s.type === 'inbound-rtp' && s.kind === 'audio' && s.packetsReceived > 1)
window.transport = async () => {
  const stats = await peer.getStats()
  for (let s of stats.values()) {
    if (s.type !== 'transport' || !s.selectedCandidatePairId) continue
    const pair = stats.get(s.selectedCandidatePairId)
    return [stats.get(pair.localCandidateId).candidateType, stats.get(pair.remoteCandidateId).candidateType]
  }
}
"""

BRIDGE = """
window.chrome = window.chrome || {}
window.chrome.webview = {
  addEventListener(type, cb) { window.deliver = data => setTimeout(() => cb({data}), 0) },
  postMessage(m) {
    if (m.type === 'ready') deliver({type:'config',autoStart:true,autoReconnect:true})
    if (m.type === 'save') deliver({type:'saved',ok:true})
    if (m.type === 'show') {
      window.strip = m
      if (!window.noAck) deliver({type:'shown',id:m.id})
    }
    if (m.type === 'hide') window.strip = null
    if (m.type === 'status') window.online = m.online
  }
}
"""


def asset(route):
    path = (WEB / urlsplit(route.request.url).path.lstrip('/')).resolve()
    if not path.is_relative_to(WEB) or not path.is_file():
        return route.abort()
    route.fulfill(path=path, content_type={'.js':'text/javascript', '.html':'text/html; charset=utf-8',
                  '.css':'text/css'}.get(path.suffix, 'image/png'))


def poll(page, expr):
    deadline = time.monotonic() + 15
    while not page.evaluate(expr):
        if time.monotonic() > deadline:
            raise AssertionError(expr)
        page.wait_for_timeout(60)


def hold_call(teacher, room, seconds):
    if not seconds:
        return
    start = time.monotonic()
    last_frames = 0
    while True:
        remaining = seconds - (time.monotonic() - start)
        if remaining <= 0:
            return
        teacher.wait_for_timeout(min(remaining, 20) * 1000)
        assert teacher.evaluate("!active() && peer.connectionState==='connected'")
        assert room.evaluate("active()==='audio,video' && !!window.strip")
        frames = teacher.evaluate("document.querySelector('#remoteVideo').getVideoPlaybackQuality().totalVideoFrames")
        if remaining >= 1:
            assert frames > last_frames, 'Video stopped progressing'
        last_frames = frames
        print('Continuous playback %.0fs, %d frames' % (time.monotonic()-start, frames), flush=True)


def test(browser, server, turn, shots, processes, hold):
    context = browser.new_context(ignore_https_errors=True, viewport={'width':1060,'height':694})
    context.set_default_timeout(13000)
    context.add_init_script(OBSERVE.replace('POLICY', "'relay'" if turn else "'all'"))
    context.grant_permissions(['local-network-access'], origin=ROOM_ORIGIN)
    room = context.new_page()
    room.set_viewport_size({'width':480,'height':610})
    room.add_init_script(BRIDGE)
    room.route(ROOM_ORIGIN + '/**', asset)
    teacher = context.new_page()
    errors = []
    for page in (teacher, room):
        page.on('pageerror', lambda e: errors.append(str(e)))
        page.on('console', lambda m: print(m.text[:220]) if m.type == 'error' else None)
    def snap(page, name):
        if shots:
            shots.mkdir(exist_ok=True, parents=True)
            page.screenshot(path=shots / (name + '.png'))
    try:
        room.goto(ROOM_ORIGIN + '/classroom.html')
        room.fill('#pairIp', '127.0.0.1')
        room.fill('#pairPort', str(server.port))
        room.fill('#pairRoom', ROOM)
        snap(room, 'pair')
        room.fill('#pairCode', server.pair)
        room.check('#consent')
        room.click('#pairSave')
        poll(room, 'window.online')
        room.wait_for_selector('#toast', state='hidden')
        snap(room,'devices')
        room.click('#classSave')
        teacher.goto(server.origin + '/')
        snap(teacher,'login')
        teacher.fill('#password', server.secret)
        teacher.click('#login')
        teacher.wait_for_selector('#view:enabled')
        snap(teacher, 'idle')
        assert room.evaluate('tracks.length') == 0
        teacher.click('#settings')
        teacher.wait_for_selector('#teacherSave')
        teacher.wait_for_selector('#teacherMic option', state='attached')
        snap(teacher, 'settings')
        teacher.click('#cancel')
        start = time.monotonic()
        teacher.click('#view')
        teacher.wait_for_selector('#ptt:enabled')
        poll(teacher, 'document.querySelector("#remoteVideo").videoWidth > 0')
        elapsed = time.monotonic() - start
        poll(teacher, 'audioReceived()')
        paths = teacher.evaluate('transport()')
        print('video first frame %.2fs, ICE pair %s' % (elapsed, paths), flush=True)
        assert paths == (['relay','relay'] if turn else ['host','host'])
        codecs = teacher.evaluate('''async () => {
            const stats = await peer.getStats()
            return [...stats.values()].filter(s => s.type === 'inbound-rtp' && s.codecId)
              .map(s => stats.get(s.codecId).mimeType.toLowerCase())
        }''')
        print('media codecs', codecs, flush=True)
        assert 'audio/opus' in codecs and 'video/vp8' in codecs
        assert room.evaluate('active()') == 'audio,video' and room.evaluate('strip.video && strip.audio')
        assert teacher.evaluate('tracks.length') == 0
        snap(teacher,'video')
        hold_call(teacher, room, hold)
        teacher.select_option('#quality','360')
        poll(room, "tracks.some(t=>t.kind==='video' && t.getSettings().height === 360)")
        teacher.locator('#ptt').hover()
        teacher.mouse.down()
        poll(teacher, "active() === 'audio'")
        poll(room, 'audioReceived()')
        teacher.mouse.up()
        poll(teacher, "active() === ''")
        teacher.locator('#ptt').focus()
        teacher.keyboard.down('Space')
        poll(teacher, "active() === 'audio'")
        teacher.keyboard.up('Space')
        poll(teacher, "active() === ''")
        teacher.click('#duplex')
        poll(teacher, "active() === 'audio'")
        teacher.evaluate("dispatchEvent(new Event('blur'))")
        poll(teacher, "active() === ''")
        teacher.click('#hangup')
        poll(room, '!active() && !window.strip')
        teacher.wait_for_selector('#audio:enabled')
        teacher.click('#audio')
        teacher.wait_for_selector('#audioMic:enabled')
        poll(room, 'audioReceived()')
        poll(teacher, 'audioReceived()')
        assert room.evaluate("active() === 'audio' && !strip.video && strip.audio")
        snap(teacher,'voice')
        teacher.click('#audioMic')
        poll(teacher, '!active()')
        room.evaluate("deliver({type:'hangup'})")
        teacher.wait_for_selector('#view:enabled')
        poll(room, '!active() && !window.strip')
        before = room.evaluate("window.noAck = true; tracks.length")
        teacher.click('#view')
        poll(room, "!!window.strip")
        poll(room, '!window.strip')
        assert room.evaluate('tracks.length') == before
        assert not room.evaluate('!!window.violation')
        teacher.wait_for_selector('#view:enabled')
        room.evaluate("window.noAck = false")
        teacher.click('#view')
        teacher.wait_for_selector('#ptt:enabled')
        teacher.click('#duplex')
        poll(teacher, "active() === 'audio'")
        processes.close()
        poll(teacher, '!active()')
        poll(room, '!active() && !window.strip')
        processes.enter_context(server.serving())
        teacher.wait_for_selector('#view:enabled')
        assert room.evaluate('!active() && !window.strip')
        assert teacher.evaluate('!active()')
        teacher.click('#audio')
        teacher.wait_for_selector('#audioMic:enabled')
        poll(room,'audioReceived()')
        teacher.click('#audioHangup')
        poll(room,'!active() && !window.strip')
        print('PASS server restart during duplex, safe standby, new voice call after reconnect', flush=True)
        assert not errors, errors
        print('PASS pairing, video, two-way audio, hold & space, blur, voice, local stop, missing overlay', flush=True)
    except Exception:
        print(errors, flush=True)
        for p in (room, teacher):
            print(p.evaluate("({toast:document.querySelector('#toast')?.textContent, active:window.active?.(), state:window.peer?.connectionState, ice:window.peer?.iceConnectionState, online:window.online})"))
        raise
    finally:
        context.close()


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('exe', type=Path)
    ap.add_argument('--shots', type=Path)
    ap.add_argument('--hold', type=int, default=0, help='additional seconds of continuous video per mode')
    ap.add_argument('--mode', choices=['both','direct','relay'], default='both')
    args = ap.parse_args()
    with sync_playwright() as pw:
        browser = pw.chromium.launch(headless=True, args=['--use-fake-device-for-media-stream',
            '--use-fake-ui-for-media-stream','--mute-audio','--disable-background-timer-throttling',
            '--autoplay-policy=no-user-gesture-required'])
        for turn in [False, True]:
            if args.mode != 'both' and turn != (args.mode == 'relay'):
                continue
            with tempfile.TemporaryDirectory(prefix='cw-media-') as temp:
                server = TestServer(args.exe.resolve(), Path(temp), turn)
                with ExitStack() as processes:
                    processes.enter_context(server.serving())
                    test(browser, server, turn, args.shots if not turn else None, processes, args.hold)
        browser.close()



