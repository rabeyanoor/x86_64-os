import re
import time
from harness import Machine, check

VIEWER_NEXT = (381, 586)
ARCHIVE_CREATE = (430, 534)
ARCHIVE_EXTRACT = (870, 531)


def click(m, x, y):
    m.move_to(x, y)
    m.click()
    time.sleep(0.4)


def shell(m, command, timeout=30):
    m.open_app("terminal")
    return m.output(command, timeout)


def run():
    m = Machine()
    try:
        if not check("media: boot", m.boot()):
            return
        m.key("print", 1.0)
        found = m.wait_for(r"screenshot: saved (/home/rabeya100x/Pictures/Screenshot-[\d-]+\.bmp)", 10)
        check("screenshot: Print Screen saves the screen to Pictures", found, m.log()[-300:])
        out = shell(m, "ls -l Pictures")
        check("screenshot: the file belongs to the user and has the full screen",
              re.search(r"rabeya100x\s+3072054\s.*Screenshot-", out), out)
        shell(m, "cp /usr/share/backgrounds/lake.png Pictures/lake.png")

        m.open_app("image")
        check("viewer: opening the app shows the first picture",
              m.wait_for(r"viewer: opened /home/rabeya100x/Pictures/\S+ \d+x\d+", 10), m.log()[-300:])
        for _ in range(2):
            click(m, *VIEWER_NEXT)
        log = m.log()
        check("viewer: a PNG is decoded", "viewer: opened /home/rabeya100x/Pictures/lake.png 640x400" in log, log[-400:])
        check("viewer: a BMP screenshot is decoded",
              re.search(r"viewer: opened /home/rabeya100x/Pictures/Screenshot-\S+ 1280x800", log), log[-400:])

        m.open_app("screenshot")
        check("screenshot: the Screenshot app takes a picture", m.wait_for(r"screenshot: saved", 10))

        shell(m, 'write Documents/plan.txt "archive me"')
        out = shell(m, "tar cf docs.tar Documents")
        check("tar: creates an archive of a folder", "a Documents/plan.txt" in out, out)
        out = shell(m, "tar tf docs.tar")
        check("tar: lists the archive", "Documents/plan.txt" in out, out)
        out = shell(m, "mkdir unpack")
        m.output("cd unpack")
        out = m.output("tar xf ../docs.tar")
        out = m.output("cat Documents/plan.txt")
        check("tar: extracts the files with their contents", "archive me" in out, out)
        m.output("cd ..")

        m.open_app("archive")
        check("archive: the Archive Manager opens", m.wait_for(r"wm: show Archive Manager", 5))
        click(m, *ARCHIVE_CREATE)
        found = m.wait_for(r"archive: created /home/rabeya100x/Documents\.tar with (\d+) files", 10)
        check("archive: Create Archive packs the Documents folder", found and int(found.group(1)) >= 1, m.log()[-300:])
        click(m, *ARCHIVE_EXTRACT)
        check("archive: Extract Here unpacks into a new folder",
              m.wait_for(r"archive: extracted \d+ files to /home/rabeya100x/Documents-extracted", 10), m.log()[-300:])
        out = shell(m, "cat Documents-extracted/Documents/plan.txt")
        check("archive: the extracted file has the original contents", "archive me" in out, out)
        out = shell(m, "tar tf Documents.tar")
        check("archive: archives from the app can be read by tar", "Documents/plan.txt" in out, out)
    finally:
        m.stop()
