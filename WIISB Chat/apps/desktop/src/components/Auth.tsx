import { useState } from "react";
import { ArrowRight, Server, SlidersHorizontal } from "lucide-react";
import { api } from "../api";
import type { Session } from "../types";
import { Mark, Field, ErrorText, useTask } from "./UI";
import { Recover } from "./Recover";

/** An invite link is the host's address with the code after the #, so the code is never sent anywhere by itself. */
export function readInvite(text: string) {
  try {
    const url = new URL(text.trim());
    const code = new URLSearchParams(url.hash.slice(1)).get("join");
    if (!code || !["http:", "https:"].includes(url.protocol)) return null;
    return { endpoint: url.origin, code };
  } catch {
    return null;
  }
}

export function Auth({
  onLogin,
  initialError = "",
}: {
  onLogin: (s: Session) => void;
  initialError?: string;
}) {
  const [register, setRegister] = useState(false),
    [username, setUsername] = useState(""),
    [password, setPassword] = useState(""),
    [displayName, setDisplayName] = useState(""),
    [endpoint, setEndpoint] = useState(api.endpoint),
    [invite, setInvite] = useState(""),
    [joinCode, setJoinCode] = useState(""),
    [needsCode, setNeedsCode] = useState(false),
    [connection, setConnection] = useState(false),
    [recovering, setRecovering] = useState(false),
    [notice, setNotice] = useState("");
  const task = useTask();
  return (
    <main className="auth">
      <div className="auth-glow" aria-hidden="true" />
      <section className="auth-card">
        <div className="wordmark">
          <Mark />
          <span>
            WIISB <b>Chat</b>
          </span>
        </div>
        {recovering ? (
          <Recover
            endpoint={endpoint}
            onCancel={() => setRecovering(false)}
            onDone={(message) => {
              setRecovering(false);
              setRegister(false);
              setPassword("");
              setNotice(message);
            }}
          />
        ) : (
          <>
            <h2>{register ? "Make your account" : "Welcome back"}</h2>
            <p>
              {register
                ? "Your account lives on the server you join."
                : "Sign in to see what you missed."}
            </p>
            <form
              onSubmit={(e) => {
                e.preventDefault();
                void task.run(async () => {
                  api.setEndpoint(endpoint);
                  const info = await api.request("/v1/info", {}, false);
                  if (info.protocol !== 1)
                    throw new Error("This server uses an unsupported protocol.");
                  if (register && info.inviteOnly && !joinCode) {
                    setNeedsCode(true);
                    throw new Error(
                      "This server is invite-only. Paste your friend's invite link.",
                    );
                  }
                  const s = await api.request<Session>(
                    "/v1/auth/" + (register ? "register" : "login"),
                    {
                      method: "POST",
                      body: JSON.stringify({
                        username,
                        password,
                        ...(register ? { displayName } : {}),
                        ...(register && joinCode ? { joinCode } : {}),
                      }),
                    },
                    false,
                  );
                  await api.save(s);
                  onLogin(s);
                });
              }}
            >
              <Field
                label="Invite link"
                hint="Only if a friend sent you one. It fills in the server for you."
              >
                <input
                  placeholder="https://…/#join=…"
                  value={invite}
                  onChange={(e) => {
                    setInvite(e.target.value);
                    const found = readInvite(e.target.value);
                    if (found) {
                      setEndpoint(found.endpoint);
                      setJoinCode(found.code);
                      task.setError("");
                    }
                  }}
                />
              </Field>
              <Field label="Username">
                <input
                  autoComplete="username"
                  pattern="[a-z0-9_]{3,32}"
                  required
                  minLength={3}
                  maxLength={32}
                  placeholder="Your unique handle"
                  value={username}
                  onChange={(e) => setUsername(e.target.value.toLowerCase())}
                />
              </Field>
              {register && (
                <Field label="Display name">
                  <input
                    autoComplete="nickname"
                    required
                    maxLength={80}
                    placeholder="What should we call you?"
                    value={displayName}
                    onChange={(e) => setDisplayName(e.target.value)}
                  />
                </Field>
              )}
              <Field
                label="Password"
                hint={register ? "At least 10 characters." : undefined}
              >
                <input
                  autoComplete={register ? "new-password" : "current-password"}
                  required
                  type="password"
                  minLength={10}
                  maxLength={128}
                  placeholder="Enter your password"
                  value={password}
                  onChange={(e) => setPassword(e.target.value)}
                />
              </Field>
              {register && needsCode && (
                <Field label="Invite code">
                  <input
                    value={joinCode}
                    onChange={(e) => setJoinCode(e.target.value)}
                  />
                </Field>
              )}
              {!register && (
                <p className="auth-switch">
                  <button
                    type="button"
                    className="text-button"
                    onClick={() => {
                      task.setError("");
                      setNotice("");
                      setRecovering(true);
                    }}
                  >
                    Forgot password?
                  </button>
                </p>
              )}
              {notice && (
                <p role="status" className="success">
                  {notice}
                </p>
              )}
              <ErrorText error={task.error || initialError} />
              <button className="primary full" disabled={task.busy}>
                {task.busy
                  ? "Connecting…"
                  : register
                    ? "Create account"
                    : "Sign in"}
                <ArrowRight size={18} />
              </button>
            </form>
            <p className="auth-switch">
              {register ? "Already have an account?" : "New here?"}{" "}
              <button
                className="text-button"
                onClick={() => {
                  setRegister(!register);
                  task.setError("");
                }}
              >
                {register ? "Back to sign in" : "Create an account"}
              </button>
            </p>
          </>
        )}
        <div className="connection-card">
          <button onClick={() => setConnection(!connection)}>
            <Server size={17} />
            <span>
              <b>Server</b>
              <small>{endpoint}</small>
            </span>
            <SlidersHorizontal size={16} />
          </button>
          {connection && (
            <Field
              label="Server address"
              hint="Your host’s HTTPS address, or 127.0.0.1:4310 for a server on this PC."
            >
              <input
                type="url"
                value={endpoint}
                onChange={(e) => setEndpoint(e.target.value)}
              />
            </Field>
          )}
        </div>
      </section>
    </main>
  );
}
