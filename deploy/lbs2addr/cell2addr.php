<?php
declare(strict_types=1);

header('Content-Type: application/json; charset=utf-8');
header('Access-Control-Allow-Origin: *');
header('Access-Control-Allow-Methods: POST, OPTIONS');
header('Access-Control-Allow-Headers: Content-Type');

if (($_SERVER['REQUEST_METHOD'] ?? '') === 'OPTIONS') {
    http_response_code(204);
    exit;
}

function respond(int $httpCode, bool $ok, string $msg, array $data = [], array $extra = []): void
{
    http_response_code($httpCode);
    echo json_encode(array_merge([
        'ok' => $ok,
        'code' => $httpCode,
        'msg' => $msg,
        'data' => $data,
    ], $extra), JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES);
    exit;
}

function http_get_json(string $url, int $timeout = 8): ?array
{
    $ch = curl_init($url);
    curl_setopt_array($ch, [
        CURLOPT_RETURNTRANSFER => true,
        CURLOPT_CONNECTTIMEOUT => 3,
        CURLOPT_TIMEOUT => $timeout,
        CURLOPT_SSL_VERIFYPEER => true,
        CURLOPT_SSL_VERIFYHOST => 2,
        CURLOPT_USERAGENT => 'weiming-cell2addr/1.0',
    ]);
    $body = curl_exec($ch);
    $code = (int)curl_getinfo($ch, CURLINFO_HTTP_CODE);
    curl_close($ch);

    if ($body === false || $code < 200 || $code >= 300) {
        return null;
    }
    $json = json_decode((string)$body, true);
    return is_array($json) ? $json : null;
}

/* WGS84 -> GCJ-02, for AMap */
function wgs84_to_gcj02(float $lon, float $lat): array
{
    $a = 6378245.0;
    $ee = 0.00669342162296594323;

    function out_of_china(float $lon, float $lat): bool
    {
        return !($lon >= 73.66 && $lon < 135.05 && $lat >= 3.86 && $lat < 53.55);
    }
    function transform_lat(float $x, float $y): float
    {
        $ret = -100.0 + 2.0 * $x + 3.0 * $y + 0.2 * $y * $y
             + 0.1 * $x * $y + 0.2 * sqrt(abs($x));
        $ret += (20.0 * sin(6.0 * $x * M_PI) + 20.0 * sin(2.0 * $x * M_PI)) * 2.0 / 3.0;
        $ret += (20.0 * sin($y * M_PI) + 40.0 * sin($y / 3.0 * M_PI)) * 2.0 / 3.0;
        $ret += (160.0 * sin($y / 12.0 * M_PI) + 320.0 * sin($y * M_PI / 30.0)) * 2.0 / 3.0;
        return $ret;
    }
    function transform_lon(float $x, float $y): float
    {
        $ret = 300.0 + $x + 2.0 * $y + 0.1 * $x * $x
             + 0.1 * $x * $y + 0.1 * sqrt(abs($x));
        $ret += (20.0 * sin(6.0 * $x * M_PI) + 20.0 * sin(2.0 * $x * M_PI)) * 2.0 / 3.0;
        $ret += (20.0 * sin($x * M_PI) + 40.0 * sin($x / 3.0 * M_PI)) * 2.0 / 3.0;
        $ret += (150.0 * sin($x / 12.0 * M_PI) + 300.0 * sin($x / 30.0 * M_PI)) * 2.0 / 3.0;
        return $ret;
    }

    if (out_of_china($lon, $lat)) {
        return [$lon, $lat];
    }

    $dlat = transform_lat($lon - 105.0, $lat - 35.0);
    $dlon = transform_lon($lon - 105.0, $lat - 35.0);
    $radlat = $lat / 180.0 * M_PI;
    $magic = sin($radlat);
    $magic = 1 - $ee * $magic * $magic;
    $sqrtMagic = sqrt($magic);
    $dlat = ($dlat * 180.0) / (($a * (1 - $ee)) / ($magic * $sqrtMagic) * M_PI);
    $dlon = ($dlon * 180.0) / ($a / $sqrtMagic * cos($radlat) * M_PI);

    return [$lon + $dlon, $lat + $dlat];
}

if (($_SERVER['REQUEST_METHOD'] ?? '') !== 'POST') {
    respond(405, false, '只支持 POST');
}

$configFile = __DIR__ . '/config.php';
if (!is_file($configFile)) {
    respond(500, false, '服务未配置');
}
$config = require $configFile;
$ocKey = trim((string)($config['opencellid_key'] ?? ''));
$amapKey = trim((string)($config['amap_key'] ?? ''));

if ($ocKey === '') {
    respond(503, false, '未配置 OpenCellID API Key');
}
if ($amapKey === '') {
    respond(503, false, '未配置高德 Web服务 Key');
}

$raw = file_get_contents('php://input');
$input = json_decode((string)$raw, true);
if (!is_array($input)) {
    $input = $_POST;
}

$mcc = filter_input(INPUT_POST, 'mcc', FILTER_VALIDATE_INT) ?: ($input['mcc'] ?? null);
$mnc = filter_input(INPUT_POST, 'mnc', FILTER_VALIDATE_INT) ?: ($input['mnc'] ?? null);
$tac = filter_input(INPUT_POST, 'tac', FILTER_VALIDATE_INT) ?: ($input['tac'] ?? null);
$cid = filter_input(INPUT_POST, 'cid', FILTER_VALIDATE_INT) ?: ($input['cid'] ?? null);

$mcc = is_numeric($mcc) ? (int)$mcc : 0;
$mnc = is_numeric($mnc) ? (int)$mnc : 0;
$tac = is_numeric($tac) ? (int)$tac : 0;
$cid = is_numeric($cid) ? (int)$cid : 0;

if ($mcc < 100 || $mcc > 999 || $mnc < 0 || $mnc > 999 ||
    $tac < 0 || $tac > 65535 || $cid < 0 || $cid > 268435455) {
    respond(400, false, '基站参数无效');
}

$cacheDir = __DIR__ . '/cache';
if (!is_dir($cacheDir)) {
    @mkdir($cacheDir, 0750, true);
}
$cacheKey = md5("cell:$mcc:$mnc:$tac:$cid");
$cacheFile = $cacheDir . '/' . $cacheKey . '.json';
$cell = null;

if (is_file($cacheFile) && (time() - filemtime($cacheFile) < 7 * 86400)) {
    $cached = json_decode((string)file_get_contents($cacheFile), true);
    if (is_array($cached)) {
        $cell = $cached;
    }
}

$ipFallback = false;
$ipInfo = null;

if ($cell === null) {
    $url = 'https://opencellid.org/cell/get?'
         . http_build_query([
             'key' => $ocKey,
             'mcc' => $mcc,
             'mnc' => $mnc,
             'lac' => $tac,
             'cellid' => $cid,
             'radio' => 'LTE',
             'format' => 'json',
         ]);
    $cell = http_get_json($url, 10);
    if ($cell === null) {
        respond(502, false, 'OpenCellID 查询失败');
    }
    if (!isset($cell['lat'], $cell['lon'])) {
        $ipFallback = true;
    } else {
        @file_put_contents($cacheFile, json_encode($cell), LOCK_EX);
    }
}

if ($ipFallback) {
    $remoteIp = (string)($_SERVER['REMOTE_ADDR'] ?? '');
    $ipUrl = 'https://restapi.amap.com/v3/ip?' . http_build_query([
        'key' => $amapKey,
        'ip' => $remoteIp,
    ]);
    $ipInfo = http_get_json($ipUrl, 8);
    $ipLocation = '';

    if (is_array($ipInfo) && ($ipInfo['status'] ?? '0') === '1') {
        $province = $ipInfo['province'] ?? [];
        $city = $ipInfo['city'] ?? [];
        $loc = $ipInfo['location'] ?? '';

        if (is_array($province)) $province = implode('', $province);
        if (is_array($city)) $city = implode('', $city);

        if (is_string($loc) && strpos($loc, ',') !== false &&
            ($province !== '' || $city !== '')) {
            $ipLocation = $loc;
        }
    }

    if ($ipLocation === '') {
        respond(404, false, 'OpenCellID 未收录该基站，IP 粗定位也失败', [], [
            'upstream' => $cell,
            'client_ip' => $remoteIp,
        ]);
    }

    $parts = explode(',', $ipLocation);
    $gcjLon = (float)$parts[0];
    $gcjLat = (float)$parts[1];
    $wgsLon = $gcjLon;
    $wgsLat = $gcjLat;
} else {
    $wgsLon = (float)$cell['lon'];
    $wgsLat = (float)$cell['lat'];
    list($gcjLon, $gcjLat) = wgs84_to_gcj02($wgsLon, $wgsLat);
}
$location = sprintf('%.6f,%.6f', $gcjLon, $gcjLat);

$amapUrl = 'https://restapi.amap.com/v3/geocode/regeo?' . http_build_query([
    'key' => $amapKey,
    'location' => $location,
    'extensions' => 'base',
    'radius' => 1000,
]);
$geo = http_get_json($amapUrl, 8);
$address = '';
$comp = [];
if (is_array($geo) && ($geo['status'] ?? '0') === '1') {
    $regeo = $geo['regeocode'] ?? [];
    $address = (string)($regeo['formatted_address'] ?? '');
    $comp = $regeo['addressComponent'] ?? [];
} elseif ($ipFallback && is_array($ipInfo)) {
    $province = $ipInfo['province'] ?? [];
    $city = $ipInfo['city'] ?? [];
    if (is_array($province)) $province = implode('', $province);
    if (is_array($city)) $city = implode('', $city);
    $address = trim((string)$province . (string)$city);
    $comp = ['province' => $province, 'city' => $city];
}

respond(200, true, 'ok', [
    'lng' => $gcjLon,
    'lat' => $gcjLat,
    'wgs_lng' => $wgsLon,
    'wgs_lat' => $wgsLat,
    'address' => $address,
    'province' => (string)($comp['province'] ?? ''),
    'city' => (string)($comp['city'] ?? ''),
    'district' => (string)($comp['district'] ?? ''),
    'adcode' => (string)($comp['adcode'] ?? ''),
    'range' => $ipFallback ? 10000 : (isset($cell['range']) ? (int)$cell['range'] : 0),
    'source' => $ipFallback ? 'AMap IP (city-level)' : 'OpenCellID',
]);
