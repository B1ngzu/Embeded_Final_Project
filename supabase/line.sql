-- MozTrap LINE alerts on Supabase (M6) - no laptop needed
--
--   every day 08:00 (Bangkok)  pg_cron -> moztrap_line_daily()   -> one summary card about yesterday
--   every minute               pg_cron -> moztrap_alert_check()  -> urgent card only when something changed:
--                                           heater too hot, gateway offline, gateway back online
--   sending: pg_net (HTTP from inside Postgres) -> LINE Messaging API "broadcast"
--
-- Run supabase/schema.sql first, then this whole file in SQL Editor. Safe to run again.
-- The LINE token is kept in Supabase Vault (encrypted), not in this file. Once, in SQL Editor:
--   select vault.create_secret('<LINE channel access token>', 'line_channel_access_token');
-- Settings (heater limit, dashboard link, on/off):  update moztrap_line_settings set ...;
-- Send the daily card now (test):                    select moztrap_line_daily();
-- What was sent and what LINE answered:              select moztrap_line_recent();
-- Chat command "/ล่าสุด" (reply card): also deploy supabase/functions/line-webhook (see README section 5).

create extension if not exists pg_net with schema extensions;
create extension if not exists pg_cron with schema pg_catalog;

-- ---------------------------------------------------------------- tables
create table if not exists public.moztrap_line_settings (
  id             int primary key default 1 check (id = 1),   -- exactly one row
  enabled        boolean not null default true,
  heater_alert_c double precision not null default 40,
  dashboard_url  text not null default ''                     -- https link for the card button, '' = no button
);
insert into public.moztrap_line_settings (id) values (1) on conflict do nothing;

create table if not exists public.moztrap_alert_state (    -- what was already reported, so each change is sent once
  name   text primary key,                                  -- 'gateway' or 'heater:<node>'
  active boolean not null,
  since  timestamptz not null default now()
);

create table if not exists public.moztrap_line_log (       -- every card sent; LINE's answer is in net._http_response
  id         bigint generated always as identity primary key,
  ts         timestamptz not null default now(),
  kind       text not null,                                 -- 'daily' or 'alert'
  request_id bigint,
  alt        text
);

alter table public.moztrap_line_settings enable row level security;
alter table public.moztrap_alert_state   enable row level security;
alter table public.moztrap_line_log      enable row level security;
revoke all on public.moztrap_line_settings, public.moztrap_alert_state, public.moztrap_line_log from anon, authenticated;

-- ---------------------------------------------------------------- small helpers
create or replace function public.moztrap_thai_date(t timestamptz, with_time boolean default true)
returns text language sql stable as $$
  select extract(day from l)::int || ' ' ||
         (array['ม.ค.','ก.พ.','มี.ค.','เม.ย.','พ.ค.','มิ.ย.','ก.ค.','ส.ค.','ก.ย.','ต.ค.','พ.ย.','ธ.ค.'])[extract(month from l)::int]
         || ' ' || (extract(year from l)::int + 543)
         || case when with_time then ' · ' || to_char(l, 'HH24:MI') else '' end
  from (select t at time zone 'Asia/Bangkok' as l) x
$$;

create or replace function public.moztrap_f1(v double precision, unit text default '')   -- 36.45 -> '36.5' + unit, null -> '–'
returns text language sql immutable as $$
  select case when v is null then '–' else to_char(v, 'FM99990.0') || unit end
$$;

create or replace function public.moztrap_dur(d interval)   -- 7 min -> '7 นาที', 26 h -> '1 วัน 2 ชม.'
returns text language sql immutable as $$
  select case when m < 60 then greatest(m, 1) || ' นาที'
              when m < 1440 then (m / 60) || ' ชม. ' || (m % 60) || ' นาที'
              else (m / 1440) || ' วัน ' || (m % 1440 / 60) || ' ชม.' end
  from (select (extract(epoch from d) / 60)::int as m) x
$$;

-- packet delivery from seq in [t0, t1): same rule as moztrap_history() (one seq counter for status + detect,
-- a lower seq than the one before = node rebooted = new run)
create or replace function public.moztrap_delivery(t0 timestamptz, t1 timestamptz)
returns jsonb language sql stable as $$
  with seqs as (select ts, node, seq from moztrap_status    where ts >= t0 and ts < t1 and seq is not null
                union all
                select ts, node, seq from moztrap_detection where ts >= t0 and ts < t1 and seq is not null),
       marked as (select ts, node, seq, case when seq < lag(seq) over (partition by node order by ts) then 1 else 0 end as brk
                  from seqs),
       runs as (select node, seq, sum(brk) over (partition by node order by ts rows unbounded preceding) as run from marked),
       x as (select count(distinct seq) as cnt, max(seq) - min(seq) + 1 as span from runs group by node, run)
  select jsonb_build_object('recv', coalesce(sum(cnt), 0), 'exp', coalesce(sum(span), 0)) from x
$$;

-- ---------------------------------------------------------------- Flex Message building blocks
-- Same look as tools/line_alert.py: navy + lime header, stat tiles, receipt rows, transit timeline, callout.
create or replace function public.moztrap_fx_tile(label text, val text, sub text, fg text, bg text)
returns jsonb language sql immutable as $$
  select jsonb_build_object('type','box','layout','vertical','flex',1,'backgroundColor',bg,'cornerRadius','12px',
    'paddingAll','10px','spacing','xs','contents', jsonb_build_array(
      jsonb_build_object('type','text','text',coalesce(nullif(label,''),'–'),'size','xxs','color','#4A5470','wrap',true),
      jsonb_build_object('type','text','text',coalesce(nullif(val,''),'–'),'size','lg','weight','bold','color',fg,'wrap',true),
      jsonb_build_object('type','text','text',coalesce(nullif(sub,''),'–'),'size','xxs','color','#4A5470','wrap',true)))
$$;

create or replace function public.moztrap_fx_row(k text, v text)
returns jsonb language sql immutable as $$
  select jsonb_build_object('type','box','layout','horizontal','contents', jsonb_build_array(
    jsonb_build_object('type','text','text',k,'size','sm','color','#8590A8','flex',0),
    jsonb_build_object('type','text','text',coalesce(nullif(v,''),'–'),'size','sm','color','#0F1626','weight','bold',
                       'align','end','wrap',true)))
$$;

create or replace function public.moztrap_fx_step(time_txt text, txt text, dot text, last boolean)
returns jsonb language sql immutable as $$
  select jsonb_build_object('type','box','layout','horizontal','spacing','md',
    'paddingBottom', case when last then 'none' else 'md' end,
    'contents', jsonb_build_array(
      jsonb_build_object('type','text','text',time_txt,'size','xs','color','#8590A8','flex',0,'gravity','top'),
      jsonb_build_object('type','box','layout','vertical','width','10px','paddingTop','4px','contents',
        jsonb_build_array(jsonb_build_object('type','box','layout','vertical','width','10px','height','10px',
                            'cornerRadius','5px','backgroundColor',dot,'contents','[{"type":"filler"}]'::jsonb))
        || case when last then '[]'::jsonb else jsonb_build_array(
             jsonb_build_object('type','box','layout','horizontal','flex',1,'contents', jsonb_build_array(
               jsonb_build_object('type','filler'),
               jsonb_build_object('type','box','layout','vertical','width','2px','backgroundColor','#E1E6EF',
                                  'contents','[{"type":"filler"}]'::jsonb),
               jsonb_build_object('type','filler')))) end),
      jsonb_build_object('type','text','text',txt,'size','sm','color','#0F1626','wrap',true,'flex',1,'gravity','top')))
$$;

create or replace function public.moztrap_fx_card(emoji text, title text, sub text, pill text, pill_bg text, pill_fg text,
                                                  body jsonb, note text, alt text, url text)
returns jsonb language plpgsql stable as $$
declare
  header jsonb;
  b      jsonb := body;
  foot   jsonb;
begin
  header := jsonb_build_object('type','box','layout','vertical','backgroundColor','#0F1626','paddingAll','16px','spacing','sm',
    'contents', jsonb_build_array(
      jsonb_build_object('type','box','layout','horizontal','contents', jsonb_build_array(
        jsonb_build_object('type','box','layout','horizontal','spacing','sm','flex',1,'alignItems','center','contents', jsonb_build_array(
          jsonb_build_object('type','box','layout','vertical','width','8px','height','8px','cornerRadius','4px',
                             'backgroundColor','#C5F82A','contents','[{"type":"filler"}]'::jsonb),
          jsonb_build_object('type','text','text','MOZTRAP','size','xs','weight','bold','color','#C5F82A'))),
        jsonb_build_object('type','box','layout','vertical','flex',0,'backgroundColor',pill_bg,'cornerRadius','20px',
          'paddingStart','10px','paddingEnd','10px','paddingTop','2px','paddingBottom','2px','contents', jsonb_build_array(
            jsonb_build_object('type','text','text',pill,'size','xxs','weight','bold','color',pill_fg))))),
      jsonb_build_object('type','text','text',emoji || ' ' || title,'size','xl','weight','bold','color','#FFFFFF',
                         'wrap',true,'margin','md'),
      jsonb_build_object('type','text','text',coalesce(nullif(sub,''),'–'),'size','xs','color','#8590A8','wrap',true)));

  if coalesce(note, '') <> '' then      -- "what to do" callout with an orange accent bar
    b := b || jsonb_build_array(jsonb_build_object('type','box','layout','horizontal','margin','xl',
      'backgroundColor','#FDF0D6','cornerRadius','8px','contents', jsonb_build_array(
        jsonb_build_object('type','box','layout','vertical','width','4px','backgroundColor','#F76B15',
                           'contents','[{"type":"filler"}]'::jsonb),
        jsonb_build_object('type','box','layout','vertical','flex',1,'paddingAll','10px','contents', jsonb_build_array(
          jsonb_build_object('type','text','text','ควรทำ','size','xxs','weight','bold','color','#8A5700'),
          jsonb_build_object('type','text','text',note,'size','xs','color','#8A5700','wrap',true))))));
  end if;

  foot := jsonb_build_array(jsonb_build_object('type','text','text','ส่งเมื่อ ' || moztrap_thai_date(now()),
                                               'size','xxs','color','#8590A8','align','center'));
  if url like 'https://%' then          -- LINE only opens https links
    foot := jsonb_build_array(jsonb_build_object('type','button','style','primary','height','sm','color','#0F1626',
              'action', jsonb_build_object('type','uri','label','เปิด Dashboard','uri',url))) || foot;
  end if;

  return jsonb_build_object('type','flex','altText',left(alt, 400),'contents', jsonb_build_object(
    'type','bubble','size','mega','header',header,
    'body',  jsonb_build_object('type','box','layout','vertical','paddingAll','16px','contents',b),
    'footer',jsonb_build_object('type','box','layout','vertical','spacing','sm','paddingAll','12px','contents',foot)));
end $$;

-- ---------------------------------------------------------------- sending
create or replace function public.moztrap_line_send(kind text, msg jsonb)
returns bigint language plpgsql volatile security definer set search_path = public as $$
declare
  tok text;
  rid bigint;
begin
  select decrypted_secret into tok from vault.decrypted_secrets where name = 'line_channel_access_token' limit 1;
  if tok is null then
    raise warning 'MozTrap: no LINE token in Vault (line_channel_access_token), nothing sent';
    insert into moztrap_line_log (kind, alt) values (kind, 'NOT SENT: no token in Vault');
    return null;
  end if;
  rid := net.http_post(
    url     := 'https://api.line.me/v2/bot/message/broadcast',
    body    := jsonb_build_object('messages', jsonb_build_array(msg)),
    headers := jsonb_build_object('Content-Type','application/json','Authorization','Bearer ' || tok),
    timeout_milliseconds := 10000);
  insert into moztrap_line_log (kind, request_id, alt) values (kind, rid, msg ->> 'altText');
  return rid;
end $$;

-- last cards and LINE's HTTP answer (200 = sent, 429 = monthly quota used up)
create or replace function public.moztrap_line_recent(n int default 10)
returns jsonb language sql stable security definer set search_path = public as $$
  select coalesce(jsonb_agg(x order by x.ts desc), '[]'::jsonb) from (
    select l.ts, l.kind, l.alt, r.status_code, left(coalesce(r.error_msg, r.content::text), 200) as answer
    from moztrap_line_log l left join net._http_response r on r.id = l.request_id
    order by l.ts desc limit n) x
$$;

-- ---------------------------------------------------------------- daily summary card (yesterday, Bangkok time)
create or replace function public.moztrap_line_daily_card(p_day date default null)
returns jsonb language plpgsql stable security definer set search_path = public as $$
declare
  d     date := coalesce(p_day, (now() at time zone 'Asia/Bangkok')::date - 1);
  t0    timestamptz := d::timestamp at time zone 'Asia/Bangkok';
  t1    timestamptz := t0 + interval '1 day';
  s     moztrap_line_settings;
  n int; prev int; wk int; ph int; phn int; msgs int;
  conf double precision; h_avg double precision; h_max double precision;
  co2 double precision; rt double precision; rh double precision; pct double precision;
  dv jsonb; recv bigint; d_exp bigint;
  hot boolean;
  tiles jsonb; body jsonb; note text := ''; title text; diff text;
begin
  select * into s from moztrap_line_settings where id = 1;
  select count(*), avg(confidence) into n, conf from moztrap_detection where ts >= t0 and ts < t1;
  select count(*) into prev from moztrap_detection where ts >= t0 - interval '1 day' and ts < t0;
  select count(*) into wk   from moztrap_detection where ts >= t1 - interval '7 days' and ts < t1;
  select extract(hour from ts at time zone 'Asia/Bangkok')::int, count(*) into ph, phn
    from moztrap_detection where ts >= t0 and ts < t1 group by 1 order by 2 desc, 1 limit 1;
  select avg(temp_c), max(temp_c) into h_avg, h_max from moztrap_status where ts >= t0 and ts < t1;
  select avg(co2_ppm), avg(temp_c), avg(e.rh) into co2, rt, rh from moztrap_env e where ts >= t0 and ts < t1;
  select count(*) into msgs from mqtt_messages where ts >= t0 and ts < t1;
  dv := moztrap_delivery(t0, t1);
  recv := (dv ->> 'recv')::bigint;
  d_exp := (dv ->> 'exp')::bigint;
  pct := case when d_exp > 0 then recv * 100.0 / d_exp end;
  hot := coalesce(h_max >= s.heater_alert_c, false);

  diff := case when n > prev then 'มากกว่าวันก่อน +' || (n - prev)
               when n < prev then 'น้อยกว่าวันก่อน −' || (prev - n)
               else 'เท่ากับวันก่อน' end;
  tiles := jsonb_build_object('type','box','layout','horizontal','spacing','sm','contents', jsonb_build_array(
    moztrap_fx_tile('ยุงเมื่อวาน', n::text, diff,
                    case when n > 0 then '#C4283A' else '#0F1626' end, case when n > 0 then '#FDE6E8' else '#F4F6FA' end),
    moztrap_fx_tile('ฮีตเตอร์เฉลี่ย', moztrap_f1(h_avg, '°'),
                    case when h_max is null then 'ไม่มีข้อมูล' else 'สูงสุด ' || moztrap_f1(h_max, '°') end,
                    case when hot then '#8A5700' else '#0F1626' end, case when hot then '#FDF0D6' else '#F4F6FA' end),
    moztrap_fx_tile('ส่งข้อมูลสำเร็จ', moztrap_f1(pct, '%'),
                    case when d_exp > 0 then recv || '/' || d_exp || ' แพ็กเก็ต' else 'ไม่มีข้อมูล seq' end,
                    case when pct is null then '#0F1626' when pct >= 95 then '#3D6B00' else '#8A5700' end,
                    case when pct is null then '#F4F6FA' when pct >= 95 then '#E9F6D2' else '#FDF0D6' end)));

  body := jsonb_build_array(tiles,
    jsonb_build_object('type','separator','margin','xl','color','#E1E6EF'),
    jsonb_build_object('type','text','text','รายละเอียดเมื่อวาน','size','xs','weight','bold','color','#4A5470','margin','lg'),
    jsonb_build_object('type','box','layout','vertical','spacing','sm','margin','md','contents', jsonb_build_array(
      moztrap_fx_row('ช่วงที่เจอยุงบ่อยสุด', case when phn is null then '–' else
                     lpad(ph::text, 2, '0') || ':00–' || lpad(((ph + 1) % 24)::text, 2, '0') || ':00 (' || phn || ' ครั้ง)' end),
      moztrap_fx_row('ความมั่นใจ AI เฉลี่ย', case when conf is null then '–' else round(conf * 100)::int || '%' end),
      moztrap_fx_row('ยุง 7 วันล่าสุด', wk || ' ครั้ง'),
      moztrap_fx_row('CO₂ ในห้องเฉลี่ย', case when co2 is null then '–' else round(co2)::int || ' ppm' end),
      moztrap_fx_row('ห้อง (อุณหภูมิ · ความชื้น)', moztrap_f1(rt, '°C') || ' · ' || moztrap_f1(rh, '%')),
      moztrap_fx_row('ข้อความที่รับ', msgs || ' ข้อความ'))));

  if msgs = 0 then
    note := 'เมื่อวานไม่มีข้อมูลเข้าเลย เช็กไฟเลี้ยงและ Wi-Fi ของ gateway';
  elsif hot then
    note := 'ฮีตเตอร์เคยร้อนถึง ' || moztrap_f1(h_max, '°C') || ' ตรวจว่าเฟิร์มแวร์ตัดฮีตเตอร์ทำงาน';
  elsif pct < 90 then
    note := 'แพ็กเก็ตหายเกิน 10% ลองย้าย node ให้ใกล้ gateway';
  end if;

  title := case when n > 0 then 'สรุปเมื่อวาน · ยุง ' || n || ' ครั้ง' else 'สรุปเมื่อวาน · ไม่พบยุง' end;
  return moztrap_fx_card('🌅', title, moztrap_thai_date(t0, false) || ' · 00:00–24:00', 'สรุปรายวัน', '#C5F82A', '#0F1626',
    body, note,
    'MozTrap 🌅 ' || title || ' · ' || moztrap_thai_date(t0, false) || ' · ฮีตเตอร์เฉลี่ย ' || moztrap_f1(h_avg, '°C')
      || ' · ส่งข้อมูลสำเร็จ ' || moztrap_f1(pct, '%'),
    s.dashboard_url);
end $$;

create or replace function public.moztrap_line_daily()
returns bigint language plpgsql volatile security definer set search_path = public as $$
begin
  if not (select enabled from moztrap_line_settings where id = 1) then
    return null;
  end if;
  return moztrap_line_send('daily', moztrap_line_daily_card());
end $$;

-- ---------------------------------------------------------------- urgent card
-- ev: [{"k": "heater"|"offline"|"online", "txt": "...", "t": "<timestamptz>"}, ...]
create or replace function public.moztrap_line_alert_card(ev jsonb)
returns jsonb language plpgsql stable security definer set search_path = public as $$
declare
  s      moztrap_line_settings;
  kind   text;
  emoji  text; title text; pill text; pill_bg text; pill_fg text;
  heat   record;
  gw     text;
  today  int;
  steps  jsonb := '[]';
  e      jsonb;
  i      int := 0;
  cnt    int := jsonb_array_length(ev);
  note   text := '';
  hot    boolean;
  sub    text;
begin
  select * into s from moztrap_line_settings where id = 1;
  kind := case when ev @> '[{"k":"heater"}]' then 'heater' when ev @> '[{"k":"offline"}]' then 'offline' else 'online' end;
  select x.emoji, x.title, x.pill, x.bg, x.fg into emoji, title, pill, pill_bg, pill_fg from (values
    ('heater',  '🔥', 'ฮีตเตอร์ร้อนเกิน',      'ต้องตรวจสอบ', '#F76B15', '#FFFFFF'),
    ('offline', '📴', 'Gateway ขาดการติดต่อ',  'ออฟไลน์',     '#E5484D', '#FFFFFF'),
    ('online',  '✅', 'Gateway กลับมาออนไลน์', 'ปกติ',        '#C5F82A', '#0F1626')) x(k, emoji, title, pill, bg, fg)
  where x.k = kind;

  -- state right now for the tiles
  select node, temp_c into heat from moztrap_status where temp_c is not null order by ts desc limit 1;
  hot := coalesce(heat.temp_c >= s.heater_alert_c, false);
  select case when (select active from moztrap_alert_state where name = 'gateway') then 'ออฟไลน์' else 'ออนไลน์' end into gw;
  if ev @> '[{"k":"offline"}]' then gw := 'ออฟไลน์'; elsif ev @> '[{"k":"online"}]' then gw := 'ออนไลน์'; end if;
  select count(*) into today from moztrap_detection
    where ts >= date_trunc('day', now() at time zone 'Asia/Bangkok') at time zone 'Asia/Bangkok';

  for e in select * from jsonb_array_elements(ev) loop
    i := i + 1;
    steps := steps || jsonb_build_array(moztrap_fx_step(
      to_char((e ->> 't')::timestamptz at time zone 'Asia/Bangkok', 'HH24:MI'),
      case e ->> 'k' when 'heater' then '🔥 ' when 'offline' then '📴 ' else '✅ ' end || (e ->> 'txt'),
      case e ->> 'k' when 'heater' then '#F76B15' when 'offline' then '#E5484D' else '#46A758' end,
      i = cnt));
  end loop;

  if ev @> '[{"k":"heater"}]' then
    note := 'เฟิร์มแวร์ควรตัดฮีตเตอร์เอง ถ้ายังร้อนขึ้นให้ถอดปลั๊กเครื่อง';
  elsif gw = 'ออฟไลน์' then
    note := 'เช็กไฟเลี้ยงและ Wi-Fi ของ gateway';
  end if;

  sub := to_char((ev -> 0 ->> 't')::timestamptz at time zone 'Asia/Bangkok', 'HH24:MI')
         || case when cnt > 1 then ' · รวม ' || cnt || ' เรื่อง' else '' end;

  return moztrap_fx_card(emoji, title, sub, pill, pill_bg, pill_fg,
    jsonb_build_array(
      jsonb_build_object('type','box','layout','horizontal','spacing','sm','contents', jsonb_build_array(
        moztrap_fx_tile('ฮีตเตอร์', moztrap_f1(heat.temp_c, '°'), case when hot then 'เกินขีด!' else 'ปกติ 35–37°' end,
                        case when hot then '#8A5700' else '#0F1626' end, case when hot then '#FDF0D6' else '#F4F6FA' end),
        moztrap_fx_tile('Gateway', gw, 'MQTT',
                        case when gw = 'ออฟไลน์' then '#C4283A' else '#3D6B00' end,
                        case when gw = 'ออฟไลน์' then '#FDE6E8' else '#E9F6D2' end),
        moztrap_fx_tile('ยุงวันนี้', today::text, 'ตั้งแต่เที่ยงคืน', '#0F1626', '#F4F6FA'))),
      jsonb_build_object('type','separator','margin','xl','color','#E1E6EF'),
      jsonb_build_object('type','text','text','ไทม์ไลน์','size','xs','weight','bold','color','#4A5470','margin','lg'),
      jsonb_build_object('type','box','layout','vertical','margin','md','contents',steps)),
    note,
    'MozTrap ' || emoji || ' ' || title || ' · ' ||
      (select string_agg(x ->> 'txt', ' · ') from jsonb_array_elements(ev) x),
    s.dashboard_url);
end $$;

-- ---------------------------------------------------------------- urgent check (every minute)
-- Looks at the newest stored messages, compares with moztrap_alert_state and sends one card when something
-- changed. dry = true: only returns the card, sends nothing and changes no state.
create or replace function public.moztrap_alert_check(dry boolean default false)
returns jsonb language plpgsql volatile security definer set search_path = public as $$
declare
  s        moztrap_line_settings;
  ev       jsonb := '[]';
  ups      jsonb := '[]';      -- state changes, saved only after the card went out
  gw_ts    timestamptz;
  gw_val   text;
  last_any timestamptz;
  lwt_off  boolean;
  off      boolean;
  back_on  boolean;
  st       record;
  r        record;
  card     jsonb;
begin
  select * into s from moztrap_line_settings where id = 1;
  if not dry and not s.enabled then
    return null;
  end if;
  -- anti-spam: at most one urgent card per 5 minutes; anything new waits for the next check
  if not dry and exists (select 1 from moztrap_line_log where kind = 'alert' and ts > now() - interval '5 minutes') then
    return null;
  end if;

  -- gateway: offline = last online message is "0" (LWT) for 2+ min, or no data at all for 10+ min
  select m.ts, m.payload #>> '{}' into gw_ts, gw_val
    from mqtt_messages m where m.topic = 'moztrap/gateway/online' order by m.ts desc limit 1;
  select m.ts into last_any
    from mqtt_messages m where m.topic <> 'moztrap/gateway/online'
      and m.topic <> 'moztrap/probe'     -- latency probes from tools/metrics.py are not gateway data
    order by m.ts desc limit 1;
  lwt_off := coalesce(gw_val = '0' and gw_ts < now() - interval '2 minutes', false);
  off     := lwt_off or coalesce(last_any < now() - interval '10 minutes', false);
  back_on := coalesce(gw_val, '1') <> '0' and coalesce(last_any >= now() - interval '2 minutes', false);

  select * into st from moztrap_alert_state where name = 'gateway';
  if not found then                     -- first run: remember the state, do not alert about the past
    ups := ups || jsonb_build_object('name', 'gateway', 'active', off);
  elsif off and not st.active then
    ev := ev || jsonb_build_object('k', 'offline',
      'txt', case when lwt_off then 'Gateway ขาดการติดต่อ (LWT)' else 'Gateway ไม่ส่งข้อมูลเกิน 10 นาที' end,
      't', case when lwt_off then gw_ts else coalesce(last_any, now()) end);
    ups := ups || jsonb_build_object('name', 'gateway', 'active', true);
  elsif back_on and st.active then
    ev := ev || jsonb_build_object('k', 'online',
      'txt', 'Gateway กลับมาออนไลน์ (หายไป ' || moztrap_dur(now() - st.since) || ')',
      't', now());
    ups := ups || jsonb_build_object('name', 'gateway', 'active', false);
  end if;

  -- heater per node, newest status of the last 5 minutes; 2 °C band so it does not flap
  for r in select distinct on (node) node, temp_c, ts from moztrap_status
           where ts > now() - interval '5 minutes' and temp_c is not null order by node, ts desc loop
    select * into st from moztrap_alert_state where name = 'heater:' || r.node;
    if r.temp_c >= s.heater_alert_c and not coalesce(st.active, false) then
      ev := ev || jsonb_build_object('k', 'heater', 'txt', 'ฮีตเตอร์ ' || r.node || ' ร้อน ' || moztrap_f1(r.temp_c, '°C'), 't', r.ts);
      ups := ups || jsonb_build_object('name', 'heater:' || r.node, 'active', true);
    elsif r.temp_c < s.heater_alert_c - 2 and coalesce(st.active, false) then
      ups := ups || jsonb_build_object('name', 'heater:' || r.node, 'active', false);
    end if;
  end loop;

  if jsonb_array_length(ev) > 0 then
    card := moztrap_line_alert_card(ev);
    if dry then
      return card;
    end if;
    perform moztrap_line_send('alert', card);
  end if;
  if not dry then
    insert into moztrap_alert_state (name, active, since)
      select x ->> 'name', (x ->> 'active')::boolean, now() from jsonb_array_elements(ups) x
      on conflict (name) do update set active = excluded.active, since = now();
  end if;
  return card;
end $$;

-- ---------------------------------------------------------------- "/ล่าสุด" command (reply card, on demand)
-- Someone types /ล่าสุด to the LINE bot -> LINE calls the Edge Function supabase/functions/line-webhook
-- (checks LINE's signature) -> moztrap_line_webhook(body) -> reply card to that chat only.
-- Replies use the reply API: free, they do not count toward the monthly broadcast quota.
create or replace function public.moztrap_ago(t timestamptz)   -- '12 วิที่แล้ว' / '7 นาทีที่แล้ว' / '–'
returns text language sql stable as $$
  select case when t is null then '–'
              when now() - t < interval '1 minute' then greatest(extract(epoch from now() - t)::int, 0) || ' วิที่แล้ว'
              else moztrap_dur(now() - t) || 'ที่แล้ว' end
$$;

create or replace function public.moztrap_line_now_card()
returns jsonb language plpgsql stable security definer set search_path = public as $$
declare
  s       moztrap_line_settings;
  st      record;          -- newest node status (raw payload: has presence, which the view does not)
  env     record;
  gw_off  boolean;
  gw_ts   timestamptz;     -- newest gateway data of any kind
  today   int; last_det timestamptz; conf double precision;
  dv jsonb; recv bigint; d_exp bigint; pct double precision;
  hot boolean; stale boolean;
  pres text;
  steps jsonb := '[]'; a record; i int := 0; na int;
  note text := '';
begin
  select * into s from moztrap_line_settings where id = 1;
  select m.ts, coalesce(m.payload ->> 'node_id', split_part(m.topic, '/', 2)) as node,
         moztrap_num(m.payload -> 'temp_c', -40, 125) as temp_c,
         moztrap_num(m.payload -> 'sound_dbfs', -160, 20) as snd,
         m.payload -> 'presence' as presence
    into st from mqtt_messages m
    where m.topic like 'moztrap/%/status' and jsonb_typeof(m.payload) = 'object' order by m.ts desc limit 1;
  select * into env from moztrap_env order by ts desc limit 1;
  select m.ts into gw_ts from mqtt_messages m
    where m.topic like 'moztrap/%' and m.topic <> 'moztrap/gateway/online' and m.topic <> 'moztrap/probe'
    order by m.ts desc limit 1;
  gw_off := coalesce((select active from moztrap_alert_state where name = 'gateway'), false)
            or gw_ts is null or gw_ts < now() - interval '10 minutes';
  select count(*), max(ts), avg(confidence) into today, last_det, conf from moztrap_detection
    where ts >= date_trunc('day', now() at time zone 'Asia/Bangkok') at time zone 'Asia/Bangkok';
  dv := moztrap_delivery(now() - interval '1 hour', now());
  recv := (dv ->> 'recv')::bigint; d_exp := (dv ->> 'exp')::bigint;
  pct := case when d_exp > 0 then recv * 100.0 / d_exp end;
  hot := coalesce(st.temp_c >= s.heater_alert_c, false);
  stale := st.ts is null or st.ts < now() - interval '2 minutes';
  pres := case when st.presence is null or jsonb_typeof(st.presence) = 'null' then '–'
               when st.presence::text in ('1', 'true') then 'มีคน' else 'ไม่มีคน' end;

  select least(count(*), 3) into na from moztrap_line_log where kind = 'alert';
  for a in select ts, alt from moztrap_line_log where kind = 'alert' order by ts desc limit 3 loop
    i := i + 1;
    steps := steps || jsonb_build_array(moztrap_fx_step(
      to_char(a.ts at time zone 'Asia/Bangkok', 'DD/MM HH24:MI'),
      split_part(a.alt, ' ', 2) || ' ' || coalesce(nullif(split_part(a.alt, ' · ', 2), ''), a.alt),
      case when a.alt like '%🔥%' then '#F76B15' when a.alt like '%📴%' then '#E5484D' else '#46A758' end,
      i = na));
  end loop;
  if na = 0 then
    steps := jsonb_build_array(jsonb_build_object('type','text','text','ยังไม่มีแจ้งเตือน','size','sm','color','#8590A8'));
  end if;

  if hot then note := 'ฮีตเตอร์ร้อนเกิน ' || moztrap_f1(s.heater_alert_c, '°C') || ' ตรวจว่าเฟิร์มแวร์ตัดฮีตเตอร์ทำงาน';
  elsif gw_off then note := 'Gateway ไม่ส่งข้อมูล เช็กไฟเลี้ยงและ Wi-Fi';
  elsif stale then note := 'node ไม่ส่งข้อมูลเกิน 2 นาที เช็กไฟเลี้ยงของ node';
  end if;

  return moztrap_fx_card('📍', 'สถานะล่าสุด',
    'ข้อมูล ณ ' || moztrap_thai_date(coalesce(st.ts, now())) || case when st.node is not null then ' · ' || st.node else '' end,
    case when gw_off or stale then 'มีปัญหา' else 'ปกติ' end,
    case when gw_off or stale then '#E5484D' else '#C5F82A' end,
    case when gw_off or stale then '#FFFFFF' else '#0F1626' end,
    jsonb_build_array(
      jsonb_build_object('type','box','layout','horizontal','spacing','sm','contents', jsonb_build_array(
        moztrap_fx_tile('ฮีตเตอร์', moztrap_f1(st.temp_c, '°'), case when hot then 'เกินขีด!' else 'ตัด ' || moztrap_f1(s.heater_alert_c, '°') end,
                        case when hot then '#8A5700' else '#0F1626' end, case when hot then '#FDF0D6' else '#F4F6FA' end),
        moztrap_fx_tile('Gateway', case when gw_off then 'ออฟไลน์' else 'ออนไลน์' end, moztrap_ago(gw_ts),
                        case when gw_off then '#C4283A' else '#3D6B00' end, case when gw_off then '#FDE6E8' else '#E9F6D2' end),
        moztrap_fx_tile('ยุงวันนี้', today::text, case when last_det is null then 'ตั้งแต่เที่ยงคืน'
                        else 'ล่าสุด ' || to_char(last_det at time zone 'Asia/Bangkok', 'HH24:MI') end,
                        case when today > 0 then '#C4283A' else '#0F1626' end, case when today > 0 then '#FDE6E8' else '#F4F6FA' end))),
      jsonb_build_object('type','separator','margin','xl','color','#E1E6EF'),
      jsonb_build_object('type','text','text','ตอนนี้','size','xs','weight','bold','color','#4A5470','margin','lg'),
      jsonb_build_object('type','box','layout','vertical','spacing','sm','margin','md','contents', jsonb_build_array(
        moztrap_fx_row('node ส่งล่าสุด', coalesce(st.node || ' · ', '') || moztrap_ago(st.ts)),
        moztrap_fx_row('เสียง', moztrap_f1(st.snd, ' dBFS')),
        moztrap_fx_row('คนในห้อง (LD2410C)', pres),
        moztrap_fx_row('ส่งข้อมูลสำเร็จ 1 ชม.', case when pct is null then '–' else moztrap_f1(pct, '%') || ' (' || recv || '/' || d_exp || ')' end),
        moztrap_fx_row('CO₂', case when env.co2_ppm is null then '–' else round(env.co2_ppm)::int || ' ppm' end),
        moztrap_fx_row('ห้อง (อุณหภูมิ · ความชื้น)', moztrap_f1(env.temp_c, '°C') || ' · ' || moztrap_f1(env.rh, '%')),
        moztrap_fx_row('แสง', case when env.lux is null then '–' else round(env.lux)::int || ' lux' end),
        moztrap_fx_row('ค่าห้องอัปเดต', moztrap_ago(env.ts)))),
      jsonb_build_object('type','separator','margin','xl','color','#E1E6EF'),
      jsonb_build_object('type','text','text','แจ้งเตือนล่าสุด','size','xs','weight','bold','color','#4A5470','margin','lg'),
      jsonb_build_object('type','box','layout','vertical','margin','md','contents',steps)),
    note,
    'MozTrap 📍 สถานะล่าสุด · ฮีตเตอร์ ' || moztrap_f1(st.temp_c, '°C') || ' · Gateway '
      || case when gw_off then 'ออฟไลน์' else 'ออนไลน์' end || ' · ยุงวันนี้ ' || today,
    s.dashboard_url);
end $$;

create or replace function public.moztrap_line_help_msg()
returns jsonb language sql immutable as $$
  select jsonb_build_object('type','text','text',
    'คำสั่ง MozTrap' || chr(10) ||
    '/ล่าสุด  ดูสถานะตอนนี้ (ฮีตเตอร์, gateway, ยุงวันนี้, ค่าห้อง, แจ้งเตือนล่าสุด)' || chr(10) ||
    '/help  ดูคำสั่งทั้งหมด' || chr(10) || chr(10) ||
    'ทุกเช้า 08:00 จะมีสรุปของเมื่อวาน และจะแจ้งทันทีถ้า gateway หลุดหรือฮีตเตอร์ร้อนเกิน')
$$;

-- body = LINE webhook JSON (already signature-checked by the Edge Function). Replies to each command.
create or replace function public.moztrap_line_webhook(body jsonb)
returns int language plpgsql volatile security definer set search_path = public as $$
declare
  tok  text;
  e    jsonb;
  txt  text;
  msg  jsonb;
  rid  bigint;
  n    int := 0;
begin
  select decrypted_secret into tok from vault.decrypted_secrets where name = 'line_channel_access_token' limit 1;
  if tok is null or jsonb_typeof(body -> 'events') <> 'array' then
    return 0;
  end if;
  for e in select * from jsonb_array_elements(body -> 'events') loop
    msg := null;
    if e ->> 'type' = 'follow' then                                      -- someone added the bot
      msg := moztrap_line_help_msg();
    elsif e ->> 'type' = 'message' and e #>> '{message,type}' = 'text' then
      txt := lower(btrim(e #>> '{message,text}'));
      if txt in ('/ล่าสุด', 'ล่าสุด', '/สถานะ', 'สถานะ', '/now', '/status') then
        msg := moztrap_line_now_card();
      elsif txt in ('/help', 'help', '/ช่วย', '/คำสั่ง', 'คำสั่ง') or txt like '/%' then
        msg := moztrap_line_help_msg();
      end if;                                                            -- other chat text: stay quiet
    end if;
    if msg is not null and coalesce(e ->> 'replyToken', '') <> '' then
      rid := net.http_post(
        url     := 'https://api.line.me/v2/bot/message/reply',
        body    := jsonb_build_object('replyToken', e ->> 'replyToken', 'messages', jsonb_build_array(msg)),
        headers := jsonb_build_object('Content-Type','application/json','Authorization','Bearer ' || tok),
        timeout_milliseconds := 10000);
      insert into moztrap_line_log (kind, request_id, alt)
        values ('reply', rid, coalesce(msg ->> 'altText', left(msg ->> 'text', 120)));
      n := n + 1;
    end if;
  end loop;
  return n;
end $$;

-- ---------------------------------------------------------------- permissions
-- Nothing here is for the public key. service_role may only build cards (tools/supabase_check.py --line
-- checks them with LINE), read the send log, and pass signed LINE webhooks in (Edge Function line-webhook).
do $$
declare f regprocedure;
begin
  for f in select p.oid::regprocedure from pg_proc p join pg_namespace n on n.oid = p.pronamespace
           where n.nspname = 'public' and p.proname like 'moztrap\_%'
             and p.proname not in ('moztrap_history', 'moztrap_num') loop
    execute format('revoke all on function %s from public, anon, authenticated, service_role', f);
  end loop;
end $$;
grant execute on function public.moztrap_line_daily_card(date) to service_role;
grant execute on function public.moztrap_line_alert_card(jsonb) to service_role;
grant execute on function public.moztrap_line_recent(int)       to service_role;
grant execute on function public.moztrap_line_now_card()        to service_role;
grant execute on function public.moztrap_line_webhook(jsonb)    to service_role;

-- ---------------------------------------------------------------- schedule (pg_cron runs in UTC)
select cron.schedule('moztrap-line-daily',  '0 1 * * *',  $$select public.moztrap_line_daily()$$);    -- 08:00 Bangkok
select cron.schedule('moztrap-alert-check', '* * * * *',  $$select public.moztrap_alert_check()$$);
select cron.schedule('moztrap-cron-cleanup', '30 1 * * *',                                           -- keep the job log small
  $$delete from cron.job_run_details where end_time < now() - interval '3 days'$$);
-- storage: status (every 2 s) + env (every 5 s) is ~60k rows (~25 MB) a day; the free database is 500 MB.
-- M5 asks for the RAW data to be kept and readable, so nothing is deleted for now (~20 days of room).
-- After the project, if space runs out, schedule this to drop old status/env but keep detections:
--   select cron.schedule('moztrap-retention', '45 1 * * *',
--     $$delete from public.mqtt_messages where ts < now() - interval '14 days'
--         and topic <> 'moztrap/gateway/online' and coalesce(payload ->> 'event', '') <> 'detect'$$);
select cron.unschedule(jobid) from cron.job where jobname = 'moztrap-retention';
