// main/badge_web.c —— 配置面板 HTTP 服务(配网 + 个人信息 + 状态)。
// 页面内嵌为常量字符串(UTF-8);所有 JSON 响应经 cJSON 组装,天然转义;
// 所有 recv 均带显式长度上限;凭据只在 POST 内处理,不写日志。
#include "badge_web.h"

#include "badge_avatar.h"
#include "badge_ble.h"
#include "badge_config.h"
#include "badge_days.h"
#include "badge_net.h"
#include "badge_power.h"
#include "badge_theme.h"
#include "badge_ui.h"

#include "cJSON.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "badge_web";

#define RECV_MAX  512

static httpd_handle_t s_server;

// ---- 扫描完成事件 ----
// 旧实现是「非阻塞 esp_wifi_scan_start(..., false) + 固定 vTaskDelay(1600ms) + 立即取结果」,
// 而 IDF 对 esp_wifi_scan_get_ap_num() 的官方告诫是:
//   "This API can only be called when the scan is completed, otherwise it may get wrong value."
// 2.4GHz 主动扫描(默认每信道 active.max=120ms + home_chan_dwell_time 30ms,13 个信道)
// 通常要 2~4s,固定 1.6s 必然读到陈旧的计数 0 —— 表现为「扫描不到任何网络」。
// 现改为等待 WIFI_EVENT_SCAN_DONE,并设上限避免异常时长期占用 httpd 任务。
#define SCAN_MAX_AP    12      // 返回上限(与前端展示容量一致)
#define SCAN_WAIT_MS   8000    // 等待 SCAN_DONE 的上限

#define BIT_SCAN_DONE  (1 << 0)
static EventGroupHandle_t s_scan_events;
static esp_event_handler_instance_t s_scan_handler;

static void on_scan_done(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base; (void)id; (void)data;
    if (s_scan_events) xEventGroupSetBits(s_scan_events, BIT_SCAN_DONE);
}

// 统一请求日志。原实现对 /api/* 没有任何日志,导致「点击是否到达设备」在串口上
// 完全不可观测(排查配网失败时吃了大亏)。此处只在入口打一行,开销可忽略。
static void log_req(httpd_req_t *req)
{
    ESP_LOGI(TAG, "%s %s", req->method == HTTP_POST ? "POST" : "GET", req->uri);
}

// ---- 前端页面(登机牌风格,纸白 + 印章红) ----

static const char PAGE_HTML[] =
"<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
"<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
"<title>祥鹏工牌 · 配置</title><style>"
":root{--paper:#FAF7F0;--ink:#1C1C1C;--gray:#55524C;--rule:#B8B4AA;--seal:#C8102E;--gold:#E8A33D}"
"*{box-sizing:border-box}body{margin:0;background:var(--paper);color:var(--ink);"
"font:15px/1.6 -apple-system,'PingFang SC','Microsoft YaHei',sans-serif;padding:16px;max-width:520px;margin:0 auto}"
"h1{font-size:20px;margin:0 0 4px}h1 .sub{color:var(--seal);font-size:12px;letter-spacing:2px}"
".seal{display:inline-block;background:var(--seal);color:#fff;padding:2px 8px;font-size:12px;border-radius:2px;margin-left:8px}"
"section{background:#fff;border:1px solid var(--rule);border-radius:6px;padding:14px;margin:14px 0}"
"label{display:block;font-size:13px;color:var(--gray);margin:10px 0 4px}"
"input,select,textarea{width:100%;padding:8px;border:1px solid var(--rule);border-radius:4px;"
"font-size:15px;background:var(--paper);color:var(--ink)}"
"button{background:var(--seal);color:#fff;border:0;border-radius:4px;padding:10px 18px;"
"font-size:15px;cursor:pointer;margin-top:12px}"
"button.ghost{background:transparent;color:var(--seal);border:1px solid var(--seal)}"
".row{display:flex;gap:10px}.row>*{flex:1}"
".status{font-size:13px;color:var(--gray)}"
"#scanlist{margin:6px 0}"
"#scanlist .item{display:flex;justify-content:space-between;padding:7px 9px;border:1px solid var(--rule);"
"border-radius:4px;margin:4px 0;font-size:14px;cursor:pointer}"
"#scanlist .item:active{background:var(--paper)}"
"#scanlist .rssi{color:var(--gray);font-size:12px}"
"a{color:var(--seal)}"
"button:disabled{opacity:.35;cursor:not-allowed}"
"#toast{position:fixed;left:50%;bottom:30px;transform:translateX(-50%);background:var(--ink);"
"color:#fff;padding:8px 20px;border-radius:20px;display:none}"
"</style></head><body>"
"<h1>祥鹏航空 <span class=\"sub\">LUCKY AIR</span><span class=\"seal\">鹏</span></h1>"
"<div class=\"status\" id=\"status\">连接中…</div>"
"<section><b>网络</b><div class=\"status\" id=\"net\">-</div>"
"<label>WiFi 名称</label><div class=\"row\"><input id=\"ssid\" placeholder=\"扫描或输入\">"
"<button class=\"ghost\" onclick=\"scan()\">扫描</button></div>"
"<div id=\"scanlist\"></div>"
"<label>WiFi 密码</label><input id=\"pass\" type=\"password\">"
"<button onclick=\"wifi()\">连接</button></section>"
"<section><b>个人信息</b>"
"<label>姓名</label><input id=\"name\">"
"<label>部门(第一行)</label><input id=\"dept\">"
"<label>中心(第二行)</label><input id=\"center\">"
"<label>二维码内容(URL 或 vCard/MECARD 文本)</label><textarea id=\"qr\" rows=\"3\"></textarea>"
"<label>天气城市</label><select id=\"citysel\"></select>"
"<div class=\"row\"><div><label>纬度(自定义)</label><input id=\"lat\"></div>"
"<div><label>经度(自定义)</label><input id=\"lon\"></div></div>"
"<label>屏幕熄屏(无操作后)</label><select id=\"screenoff\">"
"<option value=\"0\">常亮(不熄屏)</option><option value=\"15\">15 秒</option>"
"<option value=\"30\">30 秒</option><option value=\"60\">1 分钟</option>"
"<option value=\"300\">5 分钟</option></select>"
"<label>屏幕亮度</label><select id=\"bright\">"
"<option value=\"100\">100%（最亮）</option><option value=\"80\">80%</option>"
"<option value=\"60\">60%</option><option value=\"40\">40%</option>"
"<option value=\"20\">20%（最省电）</option></select>"
"<label>和风天气 Key(可选,留空用 Open-Meteo)</label><input id=\"qkey\">"
"<label>印章字(1-2 个字,红底印章;换公司改这里)</label><input id=\"seal\" maxlength=\"2\">"
"<label>公司英文名(品牌第一行)</label><input id=\"orgen\">"
"<label>公司中文名(品牌第二行)</label><input id=\"orgcn\">"
"<label>默认形象</label><select id=\"avatar\">"
"<option value=\"0\">卡通头像</option><option value=\"1\">自定义上传</option>"
"<option value=\"2\">狗狗表情</option></select>"
"<label>配色主题</label><select id=\"theme\">"
"<option value=\"0\">纸白祥鹏</option><option value=\"1\">青瓷雾蓝</option>"
"<option value=\"2\">燕麦赭石</option><option value=\"3\">墨玉玄夜</option></select>"
"<button onclick=\"save()\">保存</button></section>"
"<section><b>自定义形象与 LOGO</b>"
"<div class=\"status\">头像 110×110(自动裁圆);LOGO 48×48(透明底 PNG 最佳)。上传即生效,断电保存。</div>"
"<div class=\"row\"><button onclick=\"pick('avatar')\">上传头像</button>"
"<button onclick=\"pick('logo')\">上传 LOGO</button></div></section>"
"<section><b>倒数日</b>"
"<div class=\"status\">设备上 UP 键长按进入查看;最多 5 条。</div>"
"<div id=\"days\"></div>"
"<button class=\"ghost\" onclick=\"saveDays()\">保存倒数日</button></section>"
"<div id=\"toast\"></div>"
"<script>"
"const CITIES={'昆明':[25.0389,102.7183],'北京':[39.9042,116.4074],'上海':[31.2304,121.4737],"
"'广州':[23.1291,113.2644],'深圳':[22.5431,114.0579],'成都':[30.5728,104.0668],'杭州':[30.2741,120.1551],"
"'西安':[34.3416,108.9398],'武汉':[30.5928,114.3055],'南京':[32.0603,118.7969],'重庆':[29.5630,106.5516],"
"'长沙':[28.2282,112.9388],'郑州':[34.7466,113.6254],'青岛':[36.0671,120.3826],'大连':[38.9140,121.6147],"
"'厦门':[24.4798,118.0894],'丽江':[26.8721,100.2303],'西双版纳':[22.0017,100.7979],'大理':[25.6065,100.2676],"
"'海口':[20.0444,110.1999],'三亚':[18.2528,109.5119],'天津':[39.3434,117.3616],'沈阳':[41.8057,123.4315],"
"'哈尔滨':[45.8038,126.5349],'乌鲁木齐':[43.8256,87.6168],'拉萨':[29.6520,91.1721],'兰州':[36.0611,103.8343],"
"'西宁':[36.6171,101.7782],'银川':[38.4872,106.2309],'南宁':[22.8170,108.3665],'贵阳':[26.6470,106.6302],"
"'福州':[26.0745,119.2965],'合肥':[31.8206,117.2272],'太原':[37.8706,112.5489],'石家庄':[38.0428,114.5149],"
"'长春':[43.8171,125.3235],'香港':[22.3193,114.1694],'澳门':[22.1987,113.5439],'台北':[25.0330,121.5654]};"
"const sel=document.getElementById('citysel');"
"for(const c in CITIES){const o=document.createElement('option');o.textContent=c;sel.appendChild(o);}"
"sel.onchange=()=>{const p=CITIES[sel.value];if(p){lat.value=p[0];lon.value=p[1];}};"
"function toast(t){const e=document.getElementById('toast');e.textContent=t;e.style.display='block';"
"setTimeout(()=>e.style.display='none',2000);}"
"async function status(){try{const r=await fetch('/api/status');const j=await r.json();"
"document.getElementById('net').textContent=j.connected?('已连接 '+j.ip):('未连接 · 配网热点 '+j.ap+' (密码 12345678)');"
"document.getElementById('status').textContent=(j.soc>=0?('电量 '+j.soc+'% · '):'')+(j.synced?'时间已同步':'时间同步中');"
"}catch(e){}}"
"async function loadCfg(){const r=await fetch('/api/config');const j=await r.json();"
// ⚠ 必须用 getElementById:裸标识符名 name 会命中浏览器内置的 window.name(字符串),
//   赋值静默失败 —— 这正是「姓名既存不进去、也回填不出来」的原因。
// ⚠⚠ 这段 JS 由 C 字符串字面量拼接而成,**字面量之间不会插入换行**,
//    因此 JS 内绝不能出现 // 行注释 —— 它会把后面整段脚本都注释掉,
//    导致浏览器丢弃整个 <script>(HTML 照常渲染,但一个 /api 都不请求)。
"const V=id=>document.getElementById(id);"
"V('name').value=j.name;V('dept').value=j.dept;V('center').value=j.center;"
"V('qr').value=j.qr;V('qkey').value=j.qkey;"
"V('seal').value=j.seal;V('orgen').value=j.orgen;V('orgcn').value=j.orgcn;"
"V('theme').value=j.theme;V('lat').value=j.lat;V('lon').value=j.lon;V('avatar').value=j.avatar;"
"if(typeof j.screenoff==='number'){V('screenoff').value=String(j.screenoff);}"
"if(typeof j.brightness==='number'){V('bright').value=String(j.brightness);}"
"if(CITIES[j.city]){sel.value=j.city;}else{lat.value=j.lat;lon.value=j.lon;}}"
"async function save(){try{const V=id=>document.getElementById(id).value;"
"const body={name:V('name'),dept:V('dept'),center:V('center'),qr:V('qr'),qkey:V('qkey'),"
"seal:V('seal'),orgen:V('orgen'),orgcn:V('orgcn'),"
"city:V('citysel'),lat:parseFloat(V('lat'))||0,lon:parseFloat(V('lon'))||0,"
"avatar:parseInt(V('avatar')),theme:parseInt(V('theme')),screenoff:parseInt(V('screenoff')),"
        "brightness:parseInt(V('bright'))};"
"const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});"
"const t=await r.text();"
"toast(r.ok?'已保存':('保存失败 HTTP '+r.status+' '+t).slice(0,90));}catch(e){toast('保存请求异常:'+e);}}"
"async function wifi(){try{const s=(document.getElementById('ssid').value||'').trim();"
"if(!s){toast('请先填写 WiFi 名称');return;}"
"const p=document.getElementById('pass').value||'';"
"toast('已下发凭据,等待连接…');"
"const r=await fetch('/api/wifi',{method:'POST',headers:{'Content-Type':'application/json'},"
"body:JSON.stringify({ssid:s,pass:p})});const t=await r.text();"
"if(!r.ok){toast(('下发失败 HTTP '+r.status+' '+t).slice(0,90));return;}"
"for(let i=0;i<10;i++){await new Promise(z=>setTimeout(z,2000));"
"try{const sr=await fetch('/api/status');if(!sr.ok)continue;const sj=await sr.json();"
"if(sj.connected){toast('已连接 '+sj.ip);status();return;}}catch(e){}}"
"toast('20 秒内未连上 '+s+',请核对名称/密码并确认热点为 2.4GHz');}catch(e){toast('连接请求异常:'+e);}}"
"async function scan(){const box=document.getElementById('scanlist');toast('扫描中…(约 3 秒)');"
"try{const r=await fetch('/api/scan');const t=await r.text();"
"if(!r.ok){box.textContent='扫描失败 HTTP '+r.status+' '+t;toast('扫描失败 HTTP '+r.status);return;}"
"const j=JSON.parse(t);"
"if(!j.length){box.textContent='未扫到任何网络(请确认附近有 2.4GHz 热点)';toast('扫到 0 个网络');return;}"
"box.innerHTML='';"
"j.forEach(x=>{const d=document.createElement('div');d.className='item';"
"const a=document.createElement('span');a.textContent=x.s;"
"const b=document.createElement('span');b.className='rssi';b.textContent=x.r+' dBm';"
"d.appendChild(a);d.appendChild(b);"
"d.onclick=()=>{document.getElementById('ssid').value=x.s;toast('已填入 '+x.s);};"
"box.appendChild(d);});"
"toast('扫到 '+j.length+' 个网络,点选即可填入');}catch(e){box.textContent='扫描请求异常:'+e;toast('扫描请求异常');}}"
"const DN=5;let dayRows=[];"
"function buildDays(){const box=document.getElementById('days');box.innerHTML='';dayRows=[];"
"for(let i=0;i<DN;i++){const row=document.createElement('div');row.className='row';"
"const ni=document.createElement('input');ni.placeholder='名称(如 项目上线)';"
"const di=document.createElement('input');di.type='date';"
"row.appendChild(ni);row.appendChild(di);box.appendChild(row);dayRows.push([ni,di]);}}"
"async function loadDays(){try{const r=await fetch('/api/days');const j=await r.json();"
"for(let i=0;i<DN;i++){dayRows[i][0].value='';dayRows[i][1].value='';}"
"for(let i=0;i<j.length&&i<DN;i++){dayRows[i][0].value=j[i].name;dayRows[i][1].value=j[i].date;}}catch(e){}}"
"async function saveDays(){try{const items=[];"
"for(let i=0;i<DN;i++){const n=dayRows[i][0].value.trim();const d=dayRows[i][1].value;"
"if(n&&d)items.push({name:n,date:d});}"
"if(!items.length){toast('请至少填写一条名称和日期');return;}"
"const r=await fetch('/api/days',{method:'POST',headers:{'Content-Type':'application/json'},"
"body:JSON.stringify({items:items})});"
"toast(r.ok?'倒数日已保存':('保存失败 HTTP '+r.status));}catch(e){toast('保存异常:'+e);}}"
"function pick(kind){const inp=document.createElement('input');inp.type='file';"
"inp.accept='image/png,image/jpeg,image/webp';"
"inp.onchange=()=>{const f=inp.files[0];if(!f)return;const img=new Image();"
"img.onerror=()=>toast('图片读取失败');"
"img.onload=async()=>{try{const sz=kind==='avatar'?110:48;"
"const cv=document.createElement('canvas');cv.width=sz;cv.height=sz;"
"const cx=cv.getContext('2d');cx.imageSmoothingEnabled=true;"
"const s=Math.min(img.width,img.height);"
"cx.drawImage(img,(img.width-s)/2,(img.height-s)/2,s,s,0,0,sz,sz);"
"const d=cx.getImageData(0,0,sz,sz).data;const n=sz*sz;const out=new Uint8Array(n*3);"
"const rr=sz/2-1;"
"for(let i=0;i<n;i++){let a=d[i*4+3];"
"if(kind==='avatar'){const dx=i%sz-sz/2+0.5,dy=(i/n|0)-sz/2+0.5;"
"if(dx*dx+dy*dy>rr*rr)a=0;}"
"const p=((d[i*4]&0xF8)<<8)|((d[i*4+1]&0xFC)<<3)|(d[i*4+2]>>3);"
"out[i*2]=p&255;out[i*2+1]=p>>8;out[2*n+i]=a;}"
"toast('上传中…');"
"const r2=await fetch('/api/'+kind,{method:'POST',body:out});"
"toast(r2.ok?(kind==='avatar'?'头像已更新':'LOGO已更新'):('上传失败 HTTP '+r2.status));"
"}catch(e){toast('上传异常:'+e);}};"
"img.src=URL.createObjectURL(f);};inp.click();}"
"buildDays();loadCfg();loadDays();status();setInterval(status,3000);"
"</script></body></html>";

// ---- 工具 ----

static esp_err_t send_json_obj(httpd_req_t *req, cJSON *obj)
{
    char *text = cJSON_PrintUnformatted(obj);
    if (!text) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    httpd_resp_set_type(req, "application/json");
    // 状态/配置接口同样禁止缓存:否则浏览器可能拿旧值,掩盖真实状态。
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
    esp_err_t r = httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN);
    cJSON_free(text);
    return r;
}

// 收包缓冲须容纳全部字段的 JSON 转义(最长的是二维码内容 256B);4KB 覆盖极限输入。
static esp_err_t recv_json(httpd_req_t *req, cJSON **out)
{
    static char buf[4096];  // httpd 线程独占调用,static 避免大栈
    size_t total = 0;
    size_t want = req->content_len;
    if (want == 0 || want > sizeof(buf) - 1) return ESP_FAIL;
    while (total < want) {
        int n = httpd_req_recv(req, buf + total, (size_t)(want - total));
        if (n <= 0) return ESP_FAIL;  // 连接断开/超时
        total += (size_t)n;
    }
    buf[total] = '\0';
    *out = cJSON_Parse(buf);
    return *out ? ESP_OK : ESP_FAIL;
}

static void str_field(cJSON *obj, const char *key, char *dst, size_t cap)
{
    cJSON *item = cJSON_GetObjectItem(obj, key);
    if (cJSON_IsString(item) && item->valuestring) {
        strlcpy(dst, item->valuestring, cap);
    }
}

// ---- 上传(头像/LOGO):固定尺寸 RGB565A8 裸像素,流式直写 storage 位槽 ----

static esp_err_t handler_upload(httpd_req_t *req, badge_avatar_kind_t kind)
{
    log_req(req);
    const size_t expect = kind == BADGE_AVATAR_KIND_IMG ? BADGE_CUSTOM_IMG_BYTES
                                                        : BADGE_LOGO_IMG_BYTES;
    if (req->content_len != (int)expect) {
        ESP_LOGW(TAG, "上传尺寸不符(kind=%d): %d != %u", (int)kind,
                 (int)req->content_len, (unsigned)expect);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "size");
    }
    // httpd 任务栈 4KB:块缓冲用 static(单任务串行,无并发)。
    static uint8_t chunk[2048];
    esp_err_t err = badge_avatar_upload_begin(kind);
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "begin");
    size_t done = 0;
    while (done < expect) {
        size_t want = expect - done > sizeof(chunk) ? sizeof(chunk) : expect - done;
        int n = httpd_req_recv(req, (char *)chunk, want);
        if (n <= 0) {
            ESP_LOGW(TAG, "上传中断(kind=%d @%u)", (int)kind, (unsigned)done);
            badge_avatar_upload_abort(kind);
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "recv");
        }
        err = badge_avatar_upload_chunk(kind, chunk, (size_t)n);
        if (err != ESP_OK) {
            badge_avatar_upload_abort(kind);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "flash");
        }
        done += (size_t)n;
    }
    err = badge_avatar_upload_commit(kind);
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "commit");
    return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handler_avatar_post(httpd_req_t *req)
{
    return handler_upload(req, BADGE_AVATAR_KIND_IMG);
}

static esp_err_t handler_logo_post(httpd_req_t *req)
{
    return handler_upload(req, BADGE_AVATAR_KIND_LOGO);
}

// ---- 倒数日 ----

static esp_err_t handler_days_get(httpd_req_t *req)
{
    cJSON *arr = cJSON_CreateArray();
    if (!arr) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    for (int i = 0; i < badge_days_count(); i++) {
        const badge_day_item_t *it = &badge_days_items()[i];
        cJSON *item = cJSON_CreateObject();
        if (!item) break;
        char date[16];
        snprintf(date, sizeof(date), "%04u-%02u-%02u",
                 (unsigned)it->year, (unsigned)it->month, (unsigned)it->day);
        cJSON_AddStringToObject(item, "name", it->name);
        cJSON_AddStringToObject(item, "date", date);
        cJSON_AddItemToArray(arr, item);
    }
    esp_err_t r = send_json_obj(req, arr);
    cJSON_Delete(arr);
    return r;
}

static esp_err_t handler_days_post(httpd_req_t *req)
{
    log_req(req);
    cJSON *root = NULL;
    if (recv_json(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "json");
    }
    const cJSON *items = cJSON_GetObjectItem(root, "items");
    badge_day_item_t parsed[BADGE_DAYS_MAX];
    int n = 0;
    bool ok = cJSON_IsArray(items);
    if (ok) {
        const cJSON *it = NULL;
        cJSON_ArrayForEach(it, items) {
            if (n >= BADGE_DAYS_MAX) { ok = false; break; }
            const cJSON *name = cJSON_GetObjectItem(it, "name");
            const cJSON *date = cJSON_GetObjectItem(it, "date");
            unsigned y = 0, m = 0, d = 0;
            if (!cJSON_IsString(name) || !cJSON_IsString(date) ||
                sscanf(date->valuestring, "%u-%u-%u", &y, &m, &d) != 3 ||
                y < 2000 || y > 2999 || m < 1 || m > 12 || d < 1 || d > 31) {
                ok = false;
                break;
            }
            memset(&parsed[n], 0, sizeof(parsed[n]));
            strlcpy(parsed[n].name, name->valuestring, sizeof(parsed[n].name));
            parsed[n].year = (uint16_t)y;
            parsed[n].month = (uint8_t)m;
            parsed[n].day = (uint8_t)d;
            n++;
        }
    }
    cJSON_Delete(root);
    if (!ok || n == 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "items");
    }
    if (!badge_days_set(parsed, n)) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "nvs");
    }
    return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

// ---- Handlers ----

static esp_err_t handler_index(httpd_req_t *req)
{
    log_req(req);   // 页面是否真的从设备加载(而非浏览器缓存)一看便知
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    // ⚠ 必须禁止缓存。该页曾被浏览器缓存:此后即便设备不可达,缓存的静态页
    //   仍会正常渲染,而所有 /api/* 全部失败 —— 表现为永远「连接中…」+ 表单空白,
    //   极易误判为设备故障(实际只是打开了一个离线的旧副本)。
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    return httpd_resp_send(req, PAGE_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handler_status(httpd_req_t *req)
{
    const badge_power_state_t *pwr = badge_power_state();
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    cJSON_AddBoolToObject(root, "connected", g_badge_net.sta_connected);
    cJSON_AddStringToObject(root, "ip", g_badge_net.ip_str);
    cJSON_AddStringToObject(root, "ap", g_badge_net.ap_ssid);
    cJSON_AddBoolToObject(root, "synced", g_badge_net.time_synced);
    cJSON_AddNumberToObject(root, "soc", pwr->soc);
    cJSON_AddNumberToObject(root, "temp", g_badge_net.temperature);
    cJSON_AddBoolToObject(root, "valid", g_badge_net.weather_valid);
    // 内存水位:供 OOM 回归验证采样(等价于启动日志的 [HEAP] 探针,但不刷日志)。
    // heap_min 是上电以来的最低点,可用来发现「缓慢泄漏」。
    cJSON_AddNumberToObject(root, "heap", (double)esp_get_free_heap_size());
    cJSON_AddNumberToObject(root, "heap_min", (double)esp_get_minimum_free_heap_size());
    cJSON_AddNumberToObject(root, "heap_max_block",
                            (double)heap_caps_get_largest_free_block(
                                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    esp_err_t r = send_json_obj(req, root);
    cJSON_Delete(root);
    return r;
}

static esp_err_t handler_config_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    cJSON_AddStringToObject(root, "name", g_badge_cfg.name);
    cJSON_AddStringToObject(root, "dept", g_badge_cfg.dept);
    cJSON_AddStringToObject(root, "center", g_badge_cfg.center);
    cJSON_AddStringToObject(root, "qr", g_badge_cfg.qr);
    cJSON_AddStringToObject(root, "city", g_badge_cfg.city);
    cJSON_AddNumberToObject(root, "lat", g_badge_cfg.lat);
    cJSON_AddNumberToObject(root, "lon", g_badge_cfg.lon);
    cJSON_AddStringToObject(root, "qkey", g_badge_cfg.qweather_key);
    cJSON_AddStringToObject(root, "seal", g_badge_cfg.seal_text);
    cJSON_AddStringToObject(root, "orgen", g_badge_cfg.org_en);
    cJSON_AddStringToObject(root, "orgcn", g_badge_cfg.org_cn);
    cJSON_AddNumberToObject(root, "avatar", g_badge_cfg.avatar_mode);
    cJSON_AddNumberToObject(root, "theme", g_badge_cfg.theme);
    cJSON_AddNumberToObject(root, "screenoff", g_badge_cfg.screen_off_s);
    cJSON_AddNumberToObject(root, "brightness", g_badge_cfg.brightness);
    cJSON_AddBoolToObject(root, "apon", g_badge_net.ap_active);
    esp_err_t r = send_json_obj(req, root);
    cJSON_Delete(root);
    return r;
}

static esp_err_t handler_config_post(httpd_req_t *req)
{
    log_req(req);
    cJSON *root = NULL;
    if (recv_json(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "json");
    }
    str_field(root, "name", g_badge_cfg.name, sizeof(g_badge_cfg.name));
    str_field(root, "dept", g_badge_cfg.dept, sizeof(g_badge_cfg.dept));
    str_field(root, "center", g_badge_cfg.center, sizeof(g_badge_cfg.center));
    str_field(root, "qr", g_badge_cfg.qr, sizeof(g_badge_cfg.qr));
    str_field(root, "city", g_badge_cfg.city, sizeof(g_badge_cfg.city));
    str_field(root, "qkey", g_badge_cfg.qweather_key, sizeof(g_badge_cfg.qweather_key));
    str_field(root, "seal", g_badge_cfg.seal_text, sizeof(g_badge_cfg.seal_text));
    str_field(root, "orgen", g_badge_cfg.org_en, sizeof(g_badge_cfg.org_en));
    str_field(root, "orgcn", g_badge_cfg.org_cn, sizeof(g_badge_cfg.org_cn));
    cJSON *lat = cJSON_GetObjectItem(root, "lat");
    cJSON *lon = cJSON_GetObjectItem(root, "lon");
    if (cJSON_IsNumber(lat)) g_badge_cfg.lat = lat->valuedouble;
    if (cJSON_IsNumber(lon)) g_badge_cfg.lon = lon->valuedouble;
    cJSON *avatar = cJSON_GetObjectItem(root, "avatar");
    if (cJSON_IsNumber(avatar) && avatar->valuedouble >= 0 && avatar->valuedouble <= 2) {
        g_badge_cfg.avatar_mode = (uint8_t)avatar->valuedouble;
    }
    cJSON *theme = cJSON_GetObjectItem(root, "theme");
    if (cJSON_IsNumber(theme) && theme->valuedouble >= 0 && theme->valuedouble <= 3) {
        badge_theme_set((uint8_t)theme->valuedouble);  // 持久化 + 实时应用
    }
    // 屏幕熄屏档位:0=常亮,其余为「无操作 N 秒后熄屏」。上限 3600s,
    // 防止误填超大值导致行为不可预期。
    cJSON *soff = cJSON_GetObjectItem(root, "screenoff");
    if (cJSON_IsNumber(soff) && soff->valuedouble >= 0 && soff->valuedouble <= 3600) {
        g_badge_cfg.screen_off_s = (uint16_t)soff->valuedouble;
        badge_power_activity();   // 立即重新计时,避免改完就熄屏
    }
    // 屏幕亮度:立即生效(不等保存),否则用户调完看不到变化会以为没生效。
    cJSON *bri = cJSON_GetObjectItem(root, "brightness");
    if (cJSON_IsNumber(bri) && bri->valuedouble >= BADGE_BRIGHTNESS_MIN &&
        bri->valuedouble <= 100) {
        badge_power_set_brightness((uint8_t)bri->valuedouble);
    }
    cJSON_Delete(root);

    esp_err_t err = badge_config_save();
    badge_ui_notify_config_changed();
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "nvs");
    return httpd_resp_send(req, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handler_wifi(httpd_req_t *req)
{
    log_req(req);
    cJSON *root = NULL;
    if (recv_json(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "json");
    }
    cJSON *ssid = cJSON_GetObjectItem(root, "ssid");
    cJSON *pass = cJSON_GetObjectItem(root, "pass");
    if (!cJSON_IsString(ssid) || ssid->valuestring[0] == '\0') {
        cJSON_Delete(root);
        ESP_LOGW(TAG, "缺 ssid 字段,拒绝");
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid");
    }
    const char *pass_str = cJSON_IsString(pass) ? pass->valuestring : "";
    esp_err_t aerr = badge_net_apply_wifi(ssid->valuestring, pass_str);
    ESP_LOGI(TAG, "下发凭据 ssid=\"%s\" pass_len=%u -> %s",
             ssid->valuestring, (unsigned)strlen(pass_str), esp_err_to_name(aerr));
    cJSON_Delete(root);

    // ⚠ 这里刻意不再轮询 12 秒等结果:esp_http_server 是单任务,
    //   阻塞期间所有 /api/status 轮询(前端每 3s 一次)都会超时,
    //   反而让界面误以为设备无响应。连接结果改由前端轮询 /api/status 判定。
    cJSON *resp = cJSON_CreateObject();
    if (!resp) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    cJSON_AddBoolToObject(resp, "ok", aerr == ESP_OK);
    cJSON_AddBoolToObject(resp, "pending", true);
    esp_err_t r = send_json_obj(req, resp);
    cJSON_Delete(resp);
    return r;
}

static esp_err_t handler_scan(httpd_req_t *req)
{
    log_req(req);

    if (!s_scan_events) {
        s_scan_events = xEventGroupCreate();
        if (!s_scan_events) {
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
        }
        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            WIFI_EVENT, WIFI_EVENT_SCAN_DONE, on_scan_done, NULL, &s_scan_handler));
    }
    xEventGroupClearBits(s_scan_events, BIT_SCAN_DONE);

    wifi_scan_config_t scan_cfg = { 0 };
    scan_cfg.show_hidden = true;   // IDF 默认 false,隐藏 SSID 会漏掉
    esp_err_t serr = esp_wifi_scan_start(&scan_cfg, false);
    if (serr != ESP_OK) {
        ESP_LOGE(TAG, "扫描启动失败: %s", esp_err_to_name(serr));
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "scan");
    }

    const EventBits_t bits = xEventGroupWaitBits(
        s_scan_events, BIT_SCAN_DONE, pdFALSE, pdTRUE, pdMS_TO_TICKS(SCAN_WAIT_MS));

    uint16_t count = 0;
    static wifi_ap_record_t records[SCAN_MAX_AP];   // 静态:避免在 4KB httpd 栈上占 ~1.3KB
    if (bits & BIT_SCAN_DONE) {
        esp_wifi_scan_get_ap_num(&count);
        if (count > SCAN_MAX_AP) count = SCAN_MAX_AP;
        if (count) esp_wifi_scan_get_ap_records(&count, records);
    } else {
        // 超时:仍尝试取一次以释放驱动侧结果内存,并如实告知前端
        ESP_LOGW(TAG, "扫描超时(%d ms)", SCAN_WAIT_MS);
        esp_wifi_scan_get_ap_num(&count);
        uint16_t cap = count > SCAN_MAX_AP ? SCAN_MAX_AP : count;
        if (cap) esp_wifi_scan_get_ap_records(&cap, records);
        count = cap;
    }
    ESP_LOGI(TAG, "扫描完成: %u 个网络", (unsigned)count);

    cJSON *arr = cJSON_CreateArray();
    if (!arr) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    for (uint16_t i = 0; i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        if (!item) break;
        cJSON_AddStringToObject(item, "s", (const char *)records[i].ssid);
        cJSON_AddNumberToObject(item, "r", records[i].rssi);
        cJSON_AddItemToArray(arr, item);
    }
    esp_err_t r = send_json_obj(req, arr);
    cJSON_Delete(arr);
    return r;
}

static const httpd_uri_t routes[] = {
    { .uri = "/", .method = HTTP_GET, .handler = handler_index },
    { .uri = "/api/status", .method = HTTP_GET, .handler = handler_status },
    { .uri = "/api/config", .method = HTTP_GET, .handler = handler_config_get },
    { .uri = "/api/config", .method = HTTP_POST, .handler = handler_config_post },
    { .uri = "/api/wifi", .method = HTTP_POST, .handler = handler_wifi },
    { .uri = "/api/scan", .method = HTTP_GET, .handler = handler_scan },
    { .uri = "/api/avatar", .method = HTTP_POST, .handler = handler_avatar_post },
    { .uri = "/api/logo", .method = HTTP_POST, .handler = handler_logo_post },
    { .uri = "/api/days", .method = HTTP_GET, .handler = handler_days_get },
    { .uri = "/api/days", .method = HTTP_POST, .handler = handler_days_post },
};

esp_err_t badge_web_start(void)
{
    if (s_server) return ESP_OK;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;   // 10 条路由 + 余量
    esp_err_t err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd 启动失败: %s", esp_err_to_name(err));
        return err;
    }
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        ESP_ERROR_CHECK(httpd_register_uri_handler(s_server, &routes[i]));
    }
    ESP_LOGI(TAG, "配置面板已就绪 :80");
    return ESP_OK;
}
