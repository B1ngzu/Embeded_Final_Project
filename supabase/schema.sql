-- MozTrap storage on Supabase (M5)
--
--   gateway --MQTT--> EMQX --rule + HTTP connector--> Supabase REST: INSERT INTO mqtt_messages
--   dashboard --HTTPS (anon key)--> rpc/moztrap_history() --> History section
--
-- Paste this whole file into Supabase -> SQL Editor -> Run. It is safe to run again.
--
-- Security:
--   * mqtt_messages has RLS on and no policies: the public "anon" key can neither read nor write it.
--   * EMQX inserts with the service_role key (bypasses RLS). Keep that key only in EMQX, never in the web page.
--   * The dashboard only gets EXECUTE on moztrap_history(), which returns counts and averages, no raw rows.
-- Times are bucketed in Asia/Bangkok.

-- ---------------------------------------------------------------- raw messages (one row per MQTT message)
create table if not exists public.mqtt_messages (
  id      bigint generated always as identity primary key,
  ts      timestamptz not null default now(),     -- arrival time at Supabase
  topic   text        not null,
  payload jsonb
);
create index if not exists mqtt_messages_ts       on public.mqtt_messages (ts);
create index if not exists mqtt_messages_topic_ts on public.mqtt_messages (topic, ts);
alter table public.mqtt_messages enable row level security;
revoke all on public.mqtt_messages from anon, authenticated;
-- explicit, so it works even with "Grant API access to new tables automatically" turned off
grant select, insert, delete on public.mqtt_messages to service_role;

-- untrusted JSON value -> number in [lo, hi] or null (never fails on bad data)
create or replace function public.moztrap_num(j jsonb, lo double precision, hi double precision)
returns double precision language sql immutable as $$
  select case when jsonb_typeof(j) = 'number' and (j #>> '{}')::double precision between lo and hi
              then (j #>> '{}')::double precision end
$$;

-- ---------------------------------------------------------------- typed views (read with the service key or in the SQL editor)
create or replace view public.moztrap_status with (security_invoker = true) as
  select ts, coalesce(payload ->> 'node_id', split_part(topic, '/', 2)) as node,
         moztrap_num(payload -> 'seq', 0, 4294967295)::bigint as seq,
         moztrap_num(payload -> 'temp_c', -40, 125)  as temp_c,
         moztrap_num(payload -> 'sound_dbfs', -160, 20) as sound_dbfs
  from public.mqtt_messages
  where topic like 'moztrap/%/status' and jsonb_typeof(payload) = 'object';

create or replace view public.moztrap_detection with (security_invoker = true) as
  select ts, coalesce(payload ->> 'node_id', split_part(topic, '/', 2)) as node,
         moztrap_num(payload -> 'seq', 0, 4294967295)::bigint as seq,
         moztrap_num(payload -> 'confidence', 0, 1) as confidence
  from public.mqtt_messages
  where topic like 'moztrap/%/event' and payload ->> 'event' = 'detect';

create or replace view public.moztrap_env with (security_invoker = true) as
  select ts, moztrap_num(payload -> 'co2_ppm', 0, 40000) as co2_ppm,
         moztrap_num(payload -> 'temp_c', -40, 125)      as temp_c,
         moztrap_num(payload -> 'rh', 0, 100)            as rh,
         moztrap_num(payload -> 'lux', 0, 200000)        as lux,
         case when payload -> 'presence' in ('1', 'true') then 1
              when payload -> 'presence' in ('0', 'false') then 0 end as presence
  from public.mqtt_messages
  where topic = 'moztrap/gateway/env' and jsonb_typeof(payload) = 'object';

create or replace view public.moztrap_gateway with (security_invoker = true) as
  select ts, (payload #>> '{}') = '1' as online
  from public.mqtt_messages
  where topic = 'moztrap/gateway/online';

revoke all on public.moztrap_status, public.moztrap_detection, public.moztrap_env, public.moztrap_gateway
  from anon, authenticated;
grant select on public.moztrap_status, public.moztrap_detection, public.moztrap_env, public.moztrap_gateway
  to service_role;

-- ---------------------------------------------------------------- history summary for the dashboard
-- Same JSON shape the dashboard's History section reads (dashboard/js/history.js).
create or replace function public.moztrap_history()
returns jsonb language sql stable security definer set search_path = public as $$
with
  t as (select now() as now_utc, date_trunc('hour', now() at time zone 'Asia/Bangkok') - interval '23 hours' as h0,
               date_trunc('day', now() at time zone 'Asia/Bangkok') - interval '6 days' as d0),
  hrs as (select i, (select h0 from t) + make_interval(hours => i) as b from generate_series(0, 23) i),
  -- read only the time window first, so the hourly/daily joins stay fast as the table grows
  det_r as (select ts from moztrap_detection where ts > now() - interval '8 days'),
  env_r as (select ts, co2_ppm, temp_c, rh from moztrap_env where ts > now() - interval '25 hours'),
  det_h as (select h.i, count(d.ts) as n from hrs h
              left join det_r d on (d.ts at time zone 'Asia/Bangkok') >= h.b
                                           and (d.ts at time zone 'Asia/Bangkok') <  h.b + interval '1 hour'
            group by h.i),
  env_h as (select h.i, round(avg(e.co2_ppm)::numeric, 1) as co2, round(avg(e.temp_c)::numeric, 1) as temp,
                   round(avg(e.rh)::numeric, 1) as rh
            from hrs h left join env_r e on (e.ts at time zone 'Asia/Bangkok') >= h.b
                                              and (e.ts at time zone 'Asia/Bangkok') <  h.b + interval '1 hour'
            group by h.i),
  days as (select i, (select d0 from t) + make_interval(days => i) as b from generate_series(0, 6) i),
  det_d as (select dd.i, dd.b, count(d.ts) as n from days dd
              left join det_r d on (d.ts at time zone 'Asia/Bangkok') >= dd.b
                                           and (d.ts at time zone 'Asia/Bangkok') <  dd.b + interval '1 day'
            group by dd.i, dd.b),
  -- packet delivery from seq: the node numbers status AND detect messages with one counter;
  -- a seq lower than the one before means the node rebooted and a new run starts
  seqs as (select ts, node, seq from moztrap_status    where ts > now() - interval '24 hours' and seq is not null
           union all
           select ts, node, seq from moztrap_detection where ts > now() - interval '24 hours' and seq is not null),
  marked as (select ts, node, seq, case when seq < lag(seq) over (partition by node order by ts) then 1 else 0 end as brk
             from seqs),
  runs as (select node, seq, sum(brk) over (partition by node order by ts rows unbounded preceding) as run from marked),
  deliv as (select coalesce(sum(cnt), 0) as recv, coalesce(sum(span), 0) as exp
            from (select count(distinct seq) as cnt, max(seq) - min(seq) + 1 as span from runs group by node, run) x)
select jsonb_build_object(
  'v', 1,
  'ts', (extract(epoch from (select now_utc from t)) * 1000)::bigint,
  'hours', jsonb_build_object(
      'start', (extract(epoch from ((select h0 from t) at time zone 'Asia/Bangkok')) * 1000)::bigint,
      'det',  (select jsonb_agg(n order by i) from det_h),
      'co2',  (select jsonb_agg(co2 order by i) from env_h),
      'temp', (select jsonb_agg(temp order by i) from env_h),
      'rh',   (select jsonb_agg(rh order by i) from env_h)),
  'days', jsonb_build_object(
      'labels', (select jsonb_agg(to_char(b, 'YYYY-MM-DD') order by i) from det_d),
      'det',    (select jsonb_agg(n order by i) from det_d)),
  'today', (select n from det_d where i = 6),
  'week',  (select sum(n) from det_d),
  'total', (select count(*) from moztrap_detection),
  'since', (select (extract(epoch from min(ts)) * 1000)::bigint from mqtt_messages),
  'delivery', (select jsonb_build_object('recv', recv, 'exp', exp) from deliv),
  'msgs24', (select count(*) from mqtt_messages where ts > now() - interval '24 hours')
);
$$;
revoke all on function public.moztrap_history() from public;
grant execute on function public.moztrap_history() to anon, authenticated;
