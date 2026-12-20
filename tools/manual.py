"""Generate the offline A4 manual from the editable local HTML and test images."""
from pathlib import Path
from playwright.sync_api import sync_playwright

root = Path(__file__).resolve().parents[1]
target = root/'output'/'pdf'/'部署及使用说明.pdf'
target.parent.mkdir(exist_ok=True, parents=True)
with sync_playwright() as pw:
    browser = pw.chromium.launch()
    page = browser.new_page()
    page.route("https://**",lambda route: route.abort())
    page.goto((root/'docs'/'guide.html').as_uri())
    page.emulate_media(media='print')
    page.evaluate("document.fonts.ready")
    assert page.evaluate('[...document.images].every(i=>i.complete && i.naturalWidth>0)')
    gaps = page.evaluate('''[...document.querySelectorAll("footer")].map(f=>
        Math.floor(f.getBoundingClientRect().top - f.previousElementSibling.getBoundingClientRect().bottom))''')
    print('Space above footers (CSS px)', gaps)
    assert len(gaps)==5 and min(gaps)>=9, 'Adjust the page content before printing'
    page.pdf(path=str(target),prefer_css_page_size=True,print_background=True,tagged=True)
    browser.close()
print(target)

