"""Isolated browser checks for the WebView media bridge. No server or real devices.

Requires playwright and its Chromium runtime. Run with python tests/devices.py.
All HTTP requests are fulfilled from the local project or aborted. Speakers are muted.
"""
from pathlib import Path
from urllib.parse import urlsplit

from playwright.sync_api import sync_playwright


WEB = Path(__file__).resolve().parents[1] / "web"
ORIGIN = "https://room.classwindow.local"
BRIDGE = r"""
window.chrome ??= {}
window.out = []
window.tracks = []
window.requests = []
window.saved = []
window.inject = data => window.dispatchEvent(new MessageEvent('host',{data}))
window.last = type => out.findLast(m => m.type === type)
window.isStopped = () => tracks.every(t => t.readyState === 'ended')
chrome.webview = {
  addEventListener(_, callback) { window.addEventListener('host',callback) },
  postMessage(m) {
    out.push(m)
    if (m.type === 'hide' && !isStopped()) window.hiddenWhileActive = true
    if (m.type === 'save') {
      saved.push(m)
      queueMicrotask(() => inject({type:'saved',ok:true}))
    }
  }
}
window.sent = []
window.WebSocket = class {
  static OPEN = 1
  readyState = 1
  constructor() {
    window.socket = this
    queueMicrotask(() => this.onopen?.())
  }
  message(m) { this.onmessage({data:JSON.stringify(m)}) }
  send(body) {
    const m = JSON.parse(body)
    sent.push(m)
    if (m.type === 'hello') queueMicrotask(() => this.message({type:'welcome', online:true}))
  }
  close() { this.readyState = 3 }
}
const getDevices = navigator.mediaDevices.getUserMedia.bind(navigator.mediaDevices)
navigator.mediaDevices.getUserMedia = async constraints => {
  requests.push(constraints)
  if (window.blocked) throw new DOMException('denied','NotAllowedError')
  const stream = await getDevices(constraints)
  tracks.push(...stream.getTracks())
  if (window.delay) await new Promise(resolve => window.grant = resolve)
  return stream
}
"""


def local(route):
    url = urlsplit(route.request.url)
    if f"{url.scheme}://{url.netloc}" != ORIGIN:
        return route.abort()
    path = (WEB / url.path.lstrip("/")).resolve()
    if not path.is_relative_to(WEB) or not path.is_file():
        return route.abort()
    mime = {".css": "text/css", ".js": "text/javascript", ".html": "text/html", ".png": "image/png"}
    route.fulfill(path=path, content_type=mime[path.suffix])


def pair(page):
    page.evaluate("inject({type:'config',setupComplete:false,authorized:false})")
    page.evaluate("inject({type:'test',device:'mic'})")
    assert page.evaluate("!last('show') && !sent.length && !requests.length")
    page.fill("#pairIp", "127.0.0.1")
    page.fill("#pairPort", "4443")
    page.fill("#pairRoom", "301")
    page.fill("#pairCode", "0123456789AB")
    page.click("#pairSave")
    assert page.evaluate("!saved.length && !sent.length")
    page.check("#consent")
    page.evaluate("""() => {window.fetch = async (url, options) => {
        window.form = JSON.parse(options.body)
        return Response.json({token:'mock-token',room:'301'})
    }}""")
    page.click("#pairSave")
    page.wait_for_function("last('status')?.online")
    assert page.evaluate("""form.pairCode === '0123456789ab' && saved.length === 1 &&
        saved[0].authorized && saved[0].setupComplete && saved[0].autoStart &&
        saved[0].autoReconnect && saved[0].server === 'https://127.0.0.1:4443' &&
        !('pairCode' in saved[0]) && !requests.length""")
    assert page.locator("#pairCode").input_value() == ""


def tests(page):
    # Neither a missing acknowledgement nor one for another operation permits capture.
    page.click("#testCamera")
    page.evaluate("inject({type:'shown',id:'unrelated'})")
    page.wait_for_function("last('hide')?.id === last('show').id")
    assert page.evaluate("!requests.length")
    page.click("#testCamera")
    assert page.evaluate("last('show').video && !last('show').audio && last('show').test")
    page.evaluate("inject({type:'shown',id:last('show').id})")
    page.wait_for_function("document.querySelector('#preview').videoWidth > 0")
    assert page.evaluate("tracks.length === 1 && tracks[0].kind === 'video'")
    page.click("#testCamera")
    assert page.evaluate("isStopped() && last('hide').id === last('show').id")
    page.evaluate("inject({type:'test',device:'mic'})")
    assert page.evaluate("last('show').audio && !last('show').video")
    page.evaluate("inject({type:'shown',id:last('show').id})")
    page.wait_for_selector("#meter")
    assert page.evaluate("tracks.length === 2 && tracks[1].kind === 'audio'")
    page.evaluate("inject({type:'cancel'})")
    assert page.evaluate("isStopped() && last('hide').id === last('show').id")
    page.click("#testSpeaker")
    page.wait_for_function("document.querySelector('#testLabel').textContent.includes('测试音')")
    page.wait_for_selector("#test", state="hidden")
    assert page.evaluate("requests.length === 2 && !window.hiddenWhileActive")
    page.evaluate("window.blocked = true")
    page.click("#testMic")
    page.evaluate("inject({type:'shown',id:last('show').id})")
    page.wait_for_function("last('hide').id === last('show').id")
    assert "未获设备权限" in page.locator("#toast").inner_text()
    page.evaluate("window.blocked = false")


def late_grant(page):
    # Chromium supplies a fake stream. The wrapper holds its completion until
    # after lock. All late tracks must be stopped before the strip is hidden.
    page.evaluate("window.delay = true")
    page.click("#testCamera")
    page.evaluate("inject({type:'shown',id:last('show').id})")
    page.wait_for_function("!!window.grant")
    page.evaluate("inject({type:'lock'})")
    assert page.evaluate("last('hide').id !== last('show').id && !last('status').online")
    page.evaluate("grant()")
    page.wait_for_function("last('hide').id === last('show').id")
    assert page.evaluate("isStopped() && !window.hiddenWhileActive")
    page.evaluate("inject({type:'test',device:'mic'})")
    assert page.evaluate("requests.length === 4 && last('hide').id === last('show').id")
    page.evaluate("inject({type:'unlock'})")
    page.wait_for_function("last('status')?.online")
    assert page.evaluate("isStopped() && requests.length === 4")


def settings(page):
    # A tray test/Save can arrive before asynchronous enumeration finishes.
    page.evaluate("""() => {
        navigator.mediaDevices.enumerateDevices = async () => new Promise(() => {})
        inject({...saved[0],type:'config',cameraId:'saved-cam',micId:'saved-mic',speakerId:'saved-spk'})
    }""")
    page.wait_for_function("last('status')?.online")
    page.uncheck("#autoStart")
    page.click("#classSave")
    assert page.evaluate("""saved.at(-1).cameraId === 'saved-cam' && saved.at(-1).micId === 'saved-mic' &&
        saved.at(-1).speakerId === 'saved-spk' && !saved.at(-1).autoStart""")
    page.fill("#address", "192.168.1.100")
    page.click("#classSave")
    page.wait_for_selector("#pairForm")
    assert page.evaluate("!last('status').online && !document.getElementById('consent').checked")
    assert page.evaluate("saved.length === 2 && !sent.some(m => m.token && m.token !== 'mock-token')")
    page.click("#close")
    page.wait_for_function("last('status')?.online")
    assert page.locator("#address").input_value() == "127.0.0.1"


def teacher_safety(page):
    # This fake peer only records the teacher's uplink requests. The full
    # peer-to-peer and relayed media paths are covered by media.py.
    page.evaluate("""() => {
        window.upstream = []
        window.RTCPeerConnection = class {
          constructor() {
            this.localDescription = {type:'offer',sdp:'mock'}
            this.connectionState = 'connected'
          }
          addTransceiver() {
            return {sender:{async replaceTrack(track) {upstream.push(track)}}}
          }
          async setLocalDescription() {
            queueMicrotask(() => this.onconnectionstatechange?.())
          }
          close() {}
        }
        inject({type:'config',server:'https://127.0.0.1',room:'301',token:'test-only'})
    }""")
    page.wait_for_selector("#view:enabled")
    page.click("#view")
    page.evaluate("socket.message({type:'start',mode:'view',sessionId:'test-view'})")
    page.wait_for_selector("#ptt:enabled")
    assert page.evaluate("!requests.length")
    page.evaluate("window.delay = true")
    for operation in ("release", "blur", "hangup"):
        page.evaluate("window.grant = null")
        if operation == "release":
            page.locator("#ptt").hover()
            page.mouse.down()
        else:
            page.click("#duplex")
        page.wait_for_function("!!window.grant")
        if operation == "release":
            page.mouse.up()
        elif operation == "blur":
            page.evaluate("dispatchEvent(new Event('blur'))")
        else:
            page.click("#hangup")
        page.evaluate("grant()")
        page.wait_for_function("isStopped()")
        assert page.evaluate("!upstream.length")
    assert page.evaluate("requests.length === 3")
    page.wait_for_selector("#view:enabled")
    page.evaluate("() => {window.RTCPeerConnection = class {constructor() {throw new Error()}}}")
    page.click("#view")
    page.evaluate("socket.message({type:'start',mode:'view',sessionId:'unavailable'})")
    page.wait_for_selector("#view:enabled")
    assert page.evaluate("isStopped() && sent.at(-1).type === 'hangup'")


def main():
    with sync_playwright() as api:
        browser = api.chromium.launch(args=[
            "--use-fake-device-for-media-stream", "--use-fake-ui-for-media-stream",
            "--mute-audio", "--autoplay-policy=no-user-gesture-required",
        ])
        page = browser.new_page(viewport={"width": 720, "height": 780})
        page.set_default_timeout(8000)
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))
        page.route("**/*", local)
        page.add_init_script(BRIDGE)
        page.goto(ORIGIN + "/classroom.html")
        pair(page)
        tests(page)
        late_grant(page)
        settings(page)
        page.goto(ORIGIN + "/teacher.html")
        teacher_safety(page)
        assert not errors, errors
        browser.close()
    print("PASS: pairing, indicator gate, fake camera/mic/speaker, permission denial, late grants and PTT release")


if __name__ == "__main__":
    main()
