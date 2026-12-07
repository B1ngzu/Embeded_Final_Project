// MozTrap LINE webhook (Supabase Edge Function): chat commands such as "/ล่าสุด".
//
//   LINE -> POST here (X-Line-Signature) -> check signature with the channel secret
//        -> rpc moztrap_line_webhook(body) in supabase/line.sql -> reply card to that chat
//
// Secrets (Supabase Dashboard -> Edge Functions -> Secrets):
//   LINE_CHANNEL_SECRET   from LINE Developers -> your channel -> Basic settings -> Channel secret
//   MOZTRAP_SERVICE_KEY   optional; the sb_secret_... key. If missing, SUPABASE_SERVICE_ROLE_KEY (always set) is used.
// The LINE access token is NOT needed here: the reply is sent from the database with the token in Vault.
// Deploy with JWT verification OFF: LINE cannot send a Supabase token, the LINE signature protects this URL instead.

const enc = new TextEncoder();

async function signatureOk(raw: string, sig: string, secret: string): Promise<boolean> {
  const key = await crypto.subtle.importKey("raw", enc.encode(secret), { name: "HMAC", hash: "SHA-256" }, false, ["sign"]);
  const mac = new Uint8Array(await crypto.subtle.sign("HMAC", key, enc.encode(raw)));
  const expected = btoa(String.fromCharCode(...mac));
  if (expected.length !== sig.length) return false;
  let diff = 0;                                    // constant-time compare
  for (let i = 0; i < expected.length; i++) diff |= expected.charCodeAt(i) ^ sig.charCodeAt(i);
  return diff === 0;
}

Deno.serve(async (req) => {
  if (req.method !== "POST") return new Response("MozTrap LINE webhook", { status: 200 });

  const secret = Deno.env.get("LINE_CHANNEL_SECRET") ?? "";
  const url = Deno.env.get("SUPABASE_URL") ?? "";
  const key = Deno.env.get("MOZTRAP_SERVICE_KEY") ?? Deno.env.get("SUPABASE_SERVICE_ROLE_KEY") ?? "";
  if (!secret || !url || !key) {
    console.error("missing LINE_CHANNEL_SECRET / SUPABASE_URL / service key");
    return new Response("not configured", { status: 500 });
  }

  const raw = await req.text();
  if (raw.length > 100_000) return new Response("too large", { status: 413 });
  const sig = req.headers.get("x-line-signature") ?? "";
  if (!sig || !(await signatureOk(raw, sig, secret))) return new Response("bad signature", { status: 401 });

  let body: { events?: unknown[] };
  try {
    body = JSON.parse(raw);
  } catch {
    return new Response("bad json", { status: 400 });
  }
  if (!Array.isArray(body.events) || body.events.length === 0) return new Response("ok");   // LINE "Verify" button

  const headers: Record<string, string> = { "Content-Type": "application/json", apikey: key };
  if (key.startsWith("eyJ")) headers.Authorization = `Bearer ${key}`;   // legacy JWT key; sb_secret_ goes in apikey only
  const r = await fetch(`${url}/rest/v1/rpc/moztrap_line_webhook`, {
    method: "POST",
    headers,
    body: JSON.stringify({ body }),
  });
  if (!r.ok) console.error("moztrap_line_webhook", r.status, (await r.text()).slice(0, 300));
  return new Response("ok");                       // always 200 to LINE, or it retries / shows errors
});
