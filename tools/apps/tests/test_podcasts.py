"""Podcasts (community-apps/podcasts) against a small server that is a directory, feeds and sounds in one, with bad days."""
import functools
import http.server
import importlib.machinery
import importlib.util
import json
import os
import re
import shutil
import struct
import subprocess
import tempfile
import threading
import unittest
import urllib.parse
import urllib.request
import zlib
from email.utils import format_datetime
from datetime import datetime, timedelta, timezone
from pathlib import Path
from unittest import mock
from xml.sax.saxutils import escape, quoteattr

ROOT = Path(__file__).resolve().parents[3]
APP = ROOT / 'community-apps/podcasts'
SDK = Path(os.environ.get('Y2_SDK', ROOT.parent / 'Y2Linux/sdk'))
y2app = None


def setUpModule():
    global y2app
    if not (SDK / 'c/y2xml.c').is_file() or not shutil.which('gcc'):
        raise unittest.SkipTest('needs gcc and Y2Linux beside this folder')
    loader = importlib.machinery.SourceFileLoader('y2app_podcasts', str(SDK / 'y2app'))
    y2app = importlib.util.module_from_spec(importlib.util.spec_from_loader('y2app_podcasts', loader))
    loader.exec_module(y2app)


def png(side=200, colour=b'\x20\x60\xc0'):
    part = lambda name, data: struct.pack('>I', len(data)) + name + data + struct.pack('>I', zlib.crc32(name + data))
    return (b'\x89PNG\r\n\x1a\n' + part(b'IHDR', struct.pack('>IIBBBBB', side, side, 8, 2, 0, 0, 0))
            + part(b'IDAT', zlib.compress((b'\0' + colour * side) * side)) + part(b'IEND', b''))


class Show:
    """Episode n came out n days after 1 December 2026; the newest is the last."""
    def __init__(self, title, count):
        self.title, self.episodes, self.more = title, list(range(1, count + 1)), ''
        self.oldest_first, self.type, self.ending, self.same_day, self.head, self.dates = False, 'audio/mpeg', 'mp3', False, '', True

    def feed(self, url):
        items = []
        for n in self.episodes if self.oldest_first else reversed(self.episodes):
            when = datetime(2026, 12, 1, 5, tzinfo=timezone.utc) + (timedelta(minutes=n) if self.same_day else timedelta(days=n - 1))
            date = f'<pubDate>{format_datetime(when)}</pubDate>' if self.dates else ''
            items.append(f'<item><title>{escape(self.title)} {n}</title><guid>{escape(self.title)}-{n}</guid>{date}'
                         f'<description>&lt;p&gt;What {n} is about.&lt;/p&gt;</description><itunes:duration>{n}:30</itunes:duration>'
                         f'<enclosure url={quoteattr(f"{url}/sound/{n}.{self.ending}?from=feed&x=1")} type="{self.type}" length="0"/></item>')
        return (f'<?xml version="1.0"?><rss><channel><title>{escape(self.title)}</title><itunes:author>Ann</itunes:author>'
                f'<description>About it.</description><image><title>Not this</title><url>{url}/cover.png</url></image>{self.head}{"".join(items)}</channel></rss>')


class World:
    def __init__(self):
        self.shows, self.asked, self.apple, self.fyyd, self.missing, self.sound = {}, [], [], [], set(), bytes(range(256)) * 200
        self.slow, self.down, self.cover = 0, set(), png()
        world = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                path = urllib.parse.urlsplit(self.path).path
                world.asked.append(self.path)
                status, body = world.answer(path)
                self.send_response(status)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                try:
                    for at in range(0, len(body), 10_000):
                        self.wfile.write(body[at:at + 10_000])
                        if path.startswith('/sound') and world.slow:
                            threading.Event().wait(world.slow)
                except ConnectionError:
                    pass

            def log_message(self, *_):
                pass
        self.http = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.http.daemon_threads = True
        threading.Thread(target=functools.partial(self.http.serve_forever, 0.02), daemon=True).start()
        self.url = f'http://127.0.0.1:{self.http.server_port}'

    def answer(self, path):
        if any(path.startswith(one) for one in self.down):
            return 503, b'<html>busy</html>'
        if path in ('/search', '/lookup'):
            return 200, json.dumps({'results': self.apple}).encode()
        if path == '/0.2/search/podcast':
            return 200, json.dumps({'data': self.fyyd}).encode()
        if path == '/cover.png':
            return 200, self.cover
        if path.startswith('/sound/'):
            return (404, b'gone') if path in self.missing else (200, self.sound)
        if path[1:] in self.shows:
            return 200, self.shows[path[1:]].feed(self.url).encode()
        if path == '/page':
            return 200, b'<!DOCTYPE html><html><head><meta charset=utf-8><link rel=alternate type="application/rss+xml" href="/daily"></head><body>Hi<br></body></html>'
        return 404, b'no'

    def sounds(self):
        return [int(found[1]) for path in self.asked if (found := re.match(r'/sound/(\d+)', path))]

    def close(self):
        self.http.shutdown()
        self.http.server_close()


class PodcastsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        held = tempfile.TemporaryDirectory()
        cls.addClassCleanup(held.cleanup)
        cls.app, cls.built = Path(held.name) / 'podcasts', Path(held.name) / 'built'
        shutil.copytree(APP, cls.app, ignore=shutil.ignore_patterns('build'))
        compiled = y2app.compile_app

        def compile_once(app, compiler, backend, flags, target, last):
            if not cls.built.exists():
                compiled(app, compiler, backend, flags, cls.built, last)
            shutil.copy(cls.built, target)
        y2app.compile_app = compile_once
        cls.addClassCleanup(setattr, y2app, 'compile_app', compiled)

    def setUp(self):
        held = tempfile.TemporaryDirectory()
        self.addCleanup(held.cleanup)
        self.files = Path(held.name) / 'files'
        shutil.rmtree(self.app / 'build', ignore_errors=True)
        self.data = self.app / 'build/sim/data'
        self.data.mkdir(parents=True)
        for name in ('internal', 'sd'):
            (self.files / name).mkdir(parents=True)
        (self.data / 'settings').write_text('sd')
        self.world = World()
        self.addCleanup(self.world.close)
        patch = mock.patch.dict(os.environ, {'PODCASTS_TEST_DIRECTORY': self.world.url, 'no_proxy': '*'})
        patch.start()
        self.addCleanup(patch.stop)

    def run_app(self, script, **more):
        shots = self.app / 'build/shots'
        shutil.rmtree(shots, ignore_errors=True)
        y2app.simulate(self.app, script, shots, self.files, **more)
        return {path.stem: path.read_bytes() for path in shots.glob('*.png')}

    def add(self, name, count, keep=3, title=None, url=None):
        """A show that is subscribed already, and was never checked."""
        number = len(list(self.data.glob('show-*')))
        show = self.world.shows[name] = Show(title or name.title(), count)
        (self.data / f'show-{number}').write_text(f's\t{keep}\t0\t{show.title}\t{show.title}\tAnn\t{url or f"{self.world.url}/{name}"}\t-\na\tAbout\n')
        (self.data / 'shows').write_text(''.join(f'{one}\n' for one in range(number + 1)))
        return show

    def there(self, storage='sd'):
        own = self.files / storage / 'App Music/podcasts'
        return {path.relative_to(own).as_posix() for path in own.rglob('*') if path.is_file()}

    def days(self, *days, show='Daily'):
        return {f'{show}/2026-12-{day:02} {show} {day}.mp3' for day in days}

    def check(self, more='', wait=900, **options):
        self.run_app(f'select; wait {wait}; {more}end', **options)

    def phone(self, text, after):
        """Add Podcast, On the Phone, with this text."""
        real = subprocess.run

        def run(command, **options):
            if 'Y2_SIM_SCRIPT' not in (options.get('env') or {}):
                return real(command, **options)
            process = subprocess.Popen(command, cwd=options['cwd'], env=options['env'], stderr=subprocess.PIPE, text=True)
            for line in process.stderr:
                if found := re.search(r'on the phone: (\S+)', line):
                    urllib.request.urlopen(found[1], urllib.parse.urlencode({'f0': text}).encode(), timeout=5).read()
            process.stderr.close()
            process.wait()
            return process
        with mock.patch.object(subprocess, 'run', run):
            self.run_app(f'wait 200; wheel 1; wait 100; select; wait 1500; {after}end')

    # ---- Loading ----

    def test_the_newest_come_the_oldest_of_them_first(self):
        self.add('daily', 9)
        self.check()
        self.assertEqual(self.there(), self.days(7, 8, 9) | {'Daily/cover.png'})
        self.assertEqual(self.world.sounds(), [7, 8, 9])
        self.assertEqual((self.files / 'sd/App Music/podcasts/Daily/2026-12-09 Daily 9.mp3').read_bytes(), self.world.sound)
        # Nothing new: nothing is loaded again.
        self.check()
        self.assertEqual(self.world.sounds(), [7, 8, 9])

    def test_what_was_deleted_stays_away(self):
        self.add('daily', 9)
        self.check()
        (self.files / 'sd/App Music/podcasts/Daily/2026-12-08 Daily 8.mp3').unlink()
        self.check()
        self.assertEqual(self.there(), self.days(7, 9) | {'Daily/cover.png'})

    def test_older_ones_are_asked_about_once(self):
        show = self.add('daily', 3)
        self.check()
        show.episodes += [4, 5]
        # The focus is on Keep.
        self.check('select; wait 900; ')
        self.assertEqual(self.there(), self.days(1, 2, 3, 4, 5) | {'Daily/cover.png'})
        self.check()                                                    # no question: it ends by itself
        show.episodes += [6]
        self.check('wheel 1; wait 100; select; wait 900; ')
        self.assertEqual(self.there(), self.days(1, 2, 4, 5, 6) | {'Daily/cover.png'})

    def test_feeds_of_all_kinds(self):
        for what, expected in (('oldest', self.days(68, 69, 70)), ('same day', None), ('no dates', None), ('m4a', None)):
            with self.subTest(what):
                self.setUp()
                show = self.add('daily', 70 if what == 'oldest' else 5)
                show.oldest_first, show.same_day, show.dates = what == 'oldest', what == 'same day', what != 'no dates'
                if what == 'm4a':
                    show.type, show.ending = 'audio/x-m4a', 'm4a'
                self.check()
                there = self.there() - {'Daily/cover.png'}
                self.assertEqual(self.world.sounds(), [68, 69, 70] if what == 'oldest' else [3, 4, 5])
                self.assertEqual(len(there), 3)
                if what == 'same day':
                    self.assertIn('Daily/2026-12-01 Daily 5.mp3', there)
                if what == 'no dates':
                    self.assertEqual(there, {f'Daily/Daily {n}.mp3' for n in (3, 4, 5)})
                if what == 'm4a':
                    self.assertIn('Daily/2026-12-05 Daily 5.m4a', there)

    def test_two_of_one_name(self):
        show = self.add('daily', 2)
        show.feed = lambda url, real=show.feed: re.sub(r'Daily \d</title>', 'News</title>', real(url))
        show.same_day = True
        self.check()
        self.assertEqual(self.there() - {'Daily/cover.png'}, {'Daily/2026-12-01 News.mp3', 'Daily/2026-12-01 News (2).mp3'})

    def test_bad_days(self):
        show = self.add('daily', 5)
        self.add('other', 2)
        self.world.missing.add('/sound/4.mp3')                          # one is gone: the others come
        self.world.down.add('/other')                                   # a show's server: the other show comes
        self.check()
        self.assertEqual(self.there(), self.days(3, 5) | {'Daily/cover.png'})
        self.world.missing.clear()
        self.world.down.clear()
        self.check()                                                    # later both come
        self.assertEqual(self.there(), self.days(3, 4, 5) | self.days(1, 2, show='Other') | {'Daily/cover.png', 'Other/cover.png'})
        show.feed = lambda url: '<html>moved</html>'
        before = (self.data / 'show-0').read_text()
        self.check()
        self.assertEqual((self.data / 'show-0').read_text(), before)    # a bad answer takes nothing away

    def test_stopping_and_going_on(self):
        self.add('daily', 5)
        self.world.slow = 0.15
        self.run_app('select; wait 1700; back; wait 500; shot stopped; end')
        some = self.there() - {'Daily/cover.png'}
        self.assertTrue(len(some) < 3, some)
        self.world.slow = 0
        self.check()
        self.assertEqual(self.there(), self.days(3, 4, 5) | {'Daily/cover.png'})

    def test_told_to_end_while_loading(self):
        self.add('daily', 5)
        self.world.slow = 0.2
        self.run_app('select; wait 800; end')
        self.assertFalse([name for name in self.there() if name.endswith('.part')])

    def test_a_low_battery(self):
        self.add('daily', 2)
        self.run_app('select; wait 300; select; wait 300; end', battery='10')
        self.assertEqual(self.world.sounds(), [])
        self.run_app('select; wait 300; wheel 1; wait 100; select; wait 900; end', battery='10')
        self.assertEqual(self.world.sounds(), [1, 2])

    def test_the_storage_is_asked_for_once(self):
        (self.data / 'settings').unlink()
        self.add('daily', 1)
        self.run_app('select; wait 300; select; wait 900; end')
        self.assertIn((self.data / 'settings').read_text(), ('sd', 'internal'))
        self.assertEqual(self.there('sd') | self.there('internal'), self.days(1) | {'Daily/cover.png'})

    # ---- Choosing ----

    def test_choosing_episodes(self):
        self.add('daily', 6, keep=0)
        self.check()
        self.assertEqual(self.there(), set())
        # Its page, Episodes; the third one and the fifth; then Load at the top.
        self.run_app('wheel 1; wait 100; select; wait 200; wheel 1; wait 100; select; wait 300; wheel 2; wait 100; select; wait 100; wheel 2; wait 100; '
                     'select; wait 100; shot chosen; wheel -5; wait 100; select; wait 900; end')
        self.assertEqual(self.there(), self.days(2, 4) | {'Daily/cover.png'})
        # Select on one that is there asks, and removes it.
        self.run_app('wheel 1; wait 100; select; wait 200; wheel 1; wait 100; select; wait 300; wheel 2; wait 100; select; wait 200; wheel 1; wait 100; '
                     'select; wait 300; end')
        self.assertEqual(self.there(), self.days(2) | {'Daily/cover.png'})

    def test_chosen_ones_are_never_old(self):
        show = self.add('daily', 6, keep=1)
        self.check()
        self.run_app('wheel 1; wait 100; select; wait 200; wheel 1; wait 100; select; wait 300; wheel 3; wait 100; select; wait 100; wheel -4; wait 100; '
                     'select; wait 900; end')
        self.assertEqual(self.there(), self.days(3, 6) | {'Daily/cover.png'})
        show.episodes += [7]
        self.check('wheel 1; wait 100; select; wait 900; ')
        self.assertEqual(self.there(), self.days(3, 7) | {'Daily/cover.png'})

    def test_unsubscribing(self):
        for row, left in ((0, self.days(1, 2) | {'Daily/cover.png'}), (1, self.days(1, 2) | {'Daily/cover.png'}), (2, set())):
            with self.subTest(row):
                self.setUp()
                self.add('daily', 2)
                self.check()
                self.run_app('wheel 1; wait 100; select; wait 200; wheel 3; wait 100; select; wait 200; '
                             + (f'wheel {row}; wait 100; ' if row else '') + 'select; wait 400; end')
                self.assertEqual(self.there(), left)
                self.assertEqual((self.data / 'shows').read_text(), '' if row else '0\n')

    # ---- Adding ----

    def offer(self, directory, title, name, **more):
        url = f'{self.world.url}/{name}'
        if directory == 'apple':
            self.world.apple.append({'collectionName': title, 'artistName': 'Ann', 'feedUrl': url, **more})
        else:
            self.world.fyyd.append({'title': title, 'author': 'Ann', 'xmlURL': url, 'imgURL': f'{self.world.url}/cover.png', 'description': 'D', **more})

    def test_searching(self):
        """Both directories, each show once; what only Apple can play is left out."""
        self.world.shows['daily'] = Show('Daily', 9)
        self.offer('apple', 'Only There', 'x', feedUrl='')
        self.offer('apple', 'Other', 'nowhere')
        self.offer('fyyd', 'other', 'nowhere/')
        self.offer('fyyd', 'Daily', 'daily')
        self.phone('the daily', 'wheel 1; wait 400; shot found; select; wait 700; shot how; select; wait 900; ')
        self.assertIn('/search?media=podcast&limit=25&term=the%20daily', self.world.asked)
        self.assertEqual(self.there(), self.days(7, 8, 9) | {'Daily/cover.png'})
        saved = (self.data / 'show-0').read_text().split('\n')[0].split('\t')
        self.assertEqual((saved[1], *saved[3:7]), ('3', 'Daily', 'Daily', 'Ann', f'{self.world.url}/daily'))

    def test_one_directory_is_enough(self):
        for down in ('/search', '/0.2'):
            with self.subTest(down):
                self.setUp()
                self.world.shows['daily'] = Show('Daily', 2)
                self.offer('apple', 'Daily', 'daily')
                self.offer('fyyd', 'Daily', 'daily')
                self.world.down.add(down)
                self.phone('daily', 'select; wait 700; select; wait 900; ')
                self.assertEqual(self.there(), self.days(1, 2) | {'Daily/cover.png'})

    def test_addresses(self):
        address = self.world.url.removeprefix('http://')
        for text in (f'{self.world.url}/daily', f'feed://{address}/daily', f'feed:{self.world.url}/daily', f'{address}/daily', f'{self.world.url}/page',
                     'https://podcasts.apple.com/de/podcast/the-daily/id1200361736?l=en'):
            with self.subTest(text):
                self.world.shows['daily'] = Show('Daily', 1)
                shutil.rmtree(self.data)
                self.data.mkdir()
                (self.data / 'settings').write_text('sd')
                shutil.rmtree(self.files / 'sd/App Music', ignore_errors=True)
                self.world.apple = [{'collectionName': 'Daily', 'feedUrl': f'{self.world.url}/daily'}]
                self.phone(text, 'select; wait 1200; ')
                self.assertEqual(self.there(), self.days(1) | {'Daily/cover.png'})

    def test_what_is_no_podcast(self):
        video = self.world.shows['video'] = Show('Video', 2)
        video.type, video.ending = 'video/mp4', 'mp4'
        self.world.shows['empty'] = Show('Empty', 0)
        for name in ('video', 'empty', 'nothing', 'cover.png'):
            self.phone(f'{self.world.url}/{name}', 'shot said; select; wait 200; ')
            self.assertIn(f'/{name}', self.world.asked)
            self.assertFalse((self.data / 'shows').exists(), name)

    def test_the_same_show_twice(self):
        self.add('daily', 1)
        real, self.run_app = self.run_app, lambda script: real(script.replace('wait 200; wheel 1', 'wait 200; wheel 2; wait 100; select; wait 200; wheel 1', 1))
        self.phone(f'{self.world.url}/daily', 'select; wait 200; ')
        self.assertEqual((self.data / 'shows').read_text(), '0\n')

    def test_a_cover_that_is_no_picture(self):
        show = self.add('daily', 1)
        self.world.cover = b'<html>'
        show.title = 'AC/DC: "Live"?'                                   # the folder stays as it was named first
        self.check()
        self.assertEqual(self.there(), {'Daily/2026-12-01 AC-DC- -Live-- 1.mp3'})


if __name__ == '__main__':
    unittest.main()
