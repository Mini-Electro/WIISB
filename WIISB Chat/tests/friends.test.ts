import { test } from "node:test";
import assert from "node:assert/strict";
import { mkdtemp, rm } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";

// Each test file runs in its own process, so these apply to this server only.
process.env.HOST_FOR_FRIENDS = "true";
process.env.JOIN_CODE = "test-invite-code";
process.env.LIVEKIT_URL = "ws://127.0.0.1:7880";
const { createApp } = await import("../apps/server/src/app.js");

test("hosting for friends: invite-only sign-up, no calls, limits per visitor", async () => {
  const dataDir = await mkdtemp(join(tmpdir(), "wiisb-friends-"));
  const { app } = await createApp({ dataDir });
  try {
    const info = (await app.inject("/v1/info")).json();
    assert.equal(info.inviteOnly, true);
    assert.equal(info.media, false);
    const register = (username: string, joinCode: string | undefined, ip: string) =>
      app.inject({
        method: "POST",
        url: "/v1/auth/register",
        headers: { "cf-connecting-ip": ip },
        payload: { username, password: "a-long-test-password", joinCode },
      });
    assert.equal((await register("nocode", undefined, "203.0.113.1")).statusCode, 403);
    assert.equal((await register("wrong", "not-the-code", "203.0.113.1")).json().code, "invite_required");
    const ok = await register("friend", "test-invite-code", "203.0.113.1");
    assert.equal(ok.statusCode, 200);
    assert.ok(ok.json().access);
    // Sign-up is limited to 8 an hour per visitor: one visitor hitting the limit must not lock out another.
    for (let i = 0; i < 6; i++) await register("x" + i, "nope", "203.0.113.1");
    assert.equal((await register("blocked", "test-invite-code", "203.0.113.1")).statusCode, 429);
    assert.equal((await register("another", "test-invite-code", "203.0.113.2")).statusCode, 200);
  } finally {
    await app.close();
    await rm(dataDir, { recursive: true, force: true });
  }
});
