"""Exercise the actual local HTTP API without opening any serial port."""
import unittest
from unittest.mock import patch

import httpx

from console import ADDRESS, Console, STEPS, create_app

URL = f"http://{ADDRESS}"


class FakePad:
    def __init__(self):
        self.commands = []
        self.state = dict(radio=1, joy=1, link=1, base=1, motors=1, remote=1, guide=1,
                          input="idle", output="idle", ticket="0abc1234", stop=0, lock_ack=0)
        self.closed = False

    def reset_input_buffer(self):
        pass

    def write(self, data):
        self.commands.append(data.decode().strip())

    def readline(self, size):
        cmd = self.commands[-1]
        if cmd == "status":
            report = " ".join(f"{k}={v}" for k, v in self.state.items())
            return f"PAD v=1 {report}\n".encode()
        if cmd.startswith("hold "):
            self.state.update(hold=1, output="forward")
        if cmd == "release":
            self.state.update(hold=0, output="idle")
            return b"PAD released\n"
        if cmd == "stop":
            self.state.update(stop=1, guide=0, remote=0, hold=0)
            return b"PAD stopped\n"
        return b"PAD accepted\n"

    def close(self):
        self.closed = True


class ConsoleTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.pad = FakePad()
        self.console = Console(lambda: self.pad)
        app = create_app(self.console)
        self.client = httpx.AsyncClient(transport=httpx.ASGITransport(app=app), base_url=URL)
        self.addAsyncCleanup(self.client.aclose)

    async def status(self):
        r = await self.client.get("/api/status")
        self.assertEqual(r.status_code, 200)
        self.assertNotIn("ticket", r.json())
        return r.json()

    async def send(self, action, token="", origin=URL):
        r = await self.client.post("/api/" + action,
                                   headers={"Origin": origin, "X-Uribotto": "console", "X-Step": token})
        return r.status_code

    async def test_pages_and_local_origin(self):
        for page in ("/", "/style.css", "/panel.js"):
            r = await self.client.get(page)
            self.assertEqual(r.status_code, 200)
            self.assertIn("frame-ancestors 'none'", r.headers["Content-Security-Policy"])
        self.assertEqual((await self.client.get("/api/status", headers={"Host": "example.org"})).status_code, 403)
        self.assertEqual(await self.send("stop", origin="https://example.org"), 403)
        self.assertEqual((await self.client.post("/api/stop")).status_code, 403)
        self.assertEqual(await self.send("arm"), 403)
        self.assertEqual(await self.send("forward"), 409)
        self.assertEqual(self.pad.commands, [])

    async def test_single_use_and_recheck(self):
        for action, letter in STEPS.items():
            self.console.next_step = 0
            state = await self.status()
            self.assertEqual(await self.send(action, state["nonce"]), 200)
            self.assertEqual(self.pad.commands[-2:], ["status", f"step 0abc1234 {letter}"])
            self.assertNotIn("nonce", await self.status())
            self.console.next_step = 0
            self.assertEqual(await self.send(action, state["nonce"]), 409)

    async def test_permission_changes(self):
        for key, value in (("radio", 0), ("link", 0), ("base", 0), ("motors", 0),
                           ("remote", 0), ("guide", 0), ("stop", 1), ("input", "left"),
                           ("output", "right"), ("ticket", "00000000"), ("ticket", "invalid")):
            nonce = (await self.status())["nonce"]
            with patch.dict(self.pad.state, {key: value}):
                self.assertEqual(await self.send("forward", nonce), 409)
                self.assertNotIn("nonce", await self.status())
        self.assertEqual(set(self.pad.commands), {"status"})

    async def test_expiry_stop_and_disconnect(self):
        nonce = (await self.status())["nonce"]
        self.console.offers[nonce] = 0
        self.assertEqual(await self.send("left", nonce), 409)
        nonce = (await self.status())["nonce"]
        self.assertEqual(await self.send("stop"), 200)
        self.assertEqual(self.pad.commands[-1], "stop")
        self.assertEqual(await self.send("right", nonce), 409)
        self.assertNotIn("nonce", await self.status())
        self.console.last_use = 0
        self.console.release_idle()
        self.assertTrue(self.pad.closed)
        self.console.opener = lambda: (_ for _ in ()).throw(OSError())
        self.assertEqual((await self.client.get("/api/status")).status_code, 503)
        self.assertEqual(await self.send("stop"), 503)

    async def test_hold_renewal_and_release(self):
        self.pad.state.update(continuous=1, hold=0)

        async def held(token):
            return await self.client.post("/api/forward", headers={
                "Origin": URL, "X-Uribotto": "console", "X-Step": token, "X-Mode": "hold"})

        token = (await self.status())["nonce"]
        for _ in range(8):
            r = await held(token)
            self.assertEqual(r.status_code, 200)
            self.assertEqual(self.pad.commands[-1], "hold 0abc1234 F")
            self.assertEqual((await held(token)).status_code, 409)
            self.assertNotIn("nonce", await self.status())
            token = r.json()["renew"]
        self.assertEqual(await self.send("release"), 200)
        self.assertEqual(self.pad.commands[-1], "release")
        self.assertEqual((await held(token)).status_code, 409)
        token = (await self.status())["nonce"]
        r = await held(token)
        token = r.json()["renew"]
        self.console.renewal = (token, 0)
        self.assertEqual((await held(token)).status_code, 409)
        self.assertEqual(await self.send("stop"), 200)
        self.assertNotIn("nonce", await self.status())

    async def test_no_continuous_command_to_old_pad(self):
        token = (await self.status())["nonce"]
        self.assertEqual(self.console.handle("forward", token, True)[1], 409)
        self.assertEqual(set(self.pad.commands), {"status"})
