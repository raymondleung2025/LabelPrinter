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

if (($_SERVER['REQUEST_METHOD'] ?? '') !== 'POST') {
    respond(405, false, '只支持 POST');
}

$configFile = __DIR__ . '/config.php';
if (!is_file($configFile)) {
    respond(500, false, '服务未配置');
}
$config = require $configFile;
$key = trim((string)($config['amap_key'] ?? ''));
if ($key === '') {
    respond(503, false, '未配置高德 Web服务 Key');
}

$raw = file_get_contents('php://input');
$input = json_decode((string)$raw, true);
if (!is_array($input)) {
    $input = $_POST;
}

$lng = null;
$lat = null;

if (isset($input['location'])) {
    $parts = explode(',', (string)$input['location']);
    if (count($parts) === 2) {
        $lng = is_numeric(trim($parts[0])) ? (float)trim($parts[0]) : null;
        $lat = is_numeric(trim($parts[1])) ? (float)trim($parts[1]) : null;
    }
} else {
    $lng = isset($input['lng']) && is_numeric($input['lng']) ? (float)$input['lng'] : null;
    $lat = isset($input['lat']) && is_numeric($input['lat']) ? (float)$input['lat'] : null;
}

if ($lng === null || $lat === null) {
    respond(400, false, '缺少参数：lng/lat 或 location=经度,纬度');
}
if ($lng < -180 || $lng > 180 || $lat < -90 || $lat > 90) {
    respond(400, false, '坐标超出范围');
}

$location = sprintf('%.6f,%.6f', $lng, $lat);
$params = [
    'key' => $key,
    'location' => $location,
    'extensions' => 'base',
    'radius' => 1000,
];

if (!empty($config['amap_use_sig'])) {
    $securityKey = trim((string)($config['amap_security_key'] ?? ''));
    if ($securityKey === '') {
        respond(500, false, '已启用签名但未配置安全密钥');
    }
    ksort($params);
    $query = [];
    foreach ($params as $k => $v) {
        $query[] = $k . '=' . $v;
    }
    $params['sig'] = md5(implode('&', $query) . $securityKey);
}

$url = 'https://restapi.amap.com/v3/geocode/regeo?' . http_build_query($params);
$ch = curl_init($url);
curl_setopt_array($ch, [
    CURLOPT_RETURNTRANSFER => true,
    CURLOPT_CONNECTTIMEOUT => 3,
    CURLOPT_TIMEOUT => (int)($config['timeout'] ?? 6),
    CURLOPT_FOLLOWLOCATION => false,
    CURLOPT_SSL_VERIFYPEER => true,
    CURLOPT_SSL_VERIFYHOST => 2,
    CURLOPT_USERAGENT => 'weiming-lbs2addr/1.0',
]);
$body = curl_exec($ch);
$curlErr = curl_error($ch);
$httpCode = (int)curl_getinfo($ch, CURLINFO_HTTP_CODE);
curl_close($ch);

if ($body === false || $httpCode < 200 || $httpCode >= 300) {
    respond(502, false, '高德接口请求失败', [], [
        'upstream_http' => $httpCode,
        'upstream_error' => $curlErr,
    ]);
}

$json = json_decode((string)$body, true);
if (!is_array($json)) {
    respond(502, false, '高德接口返回格式异常');
}

if (($json['status'] ?? '0') !== '1') {
    $info = (string)($json['info'] ?? 'UNKNOWN');
    $infocode = (string)($json['infocode'] ?? '');
    $msg = '高德接口返回错误：' . $info;
    if ($infocode === '10009') {
        $msg = '高德 Key 平台不匹配：请在控制台创建【Web服务】类型的 Key';
    } elseif ($infocode === '10001') {
        $msg = '高德 Key 无效';
    } elseif ($infocode === '10003') {
        $msg = '高德 Key 今日配额已用完';
    }
    respond(502, false, $msg, [], [
        'upstream_info' => $info,
        'upstream_infocode' => $infocode,
    ]);
}

$regeo = $json['regeocode'] ?? [];
$comp = $regeo['addressComponent'] ?? [];

respond(200, true, 'ok', [
    'lng' => $lng,
    'lat' => $lat,
    'address' => (string)($regeo['formatted_address'] ?? ''),
    'province' => (string)($comp['province'] ?? ''),
    'city' => (string)($comp['city'] ?? ''),
    'district' => (string)($comp['district'] ?? ''),
    'township' => (string)($comp['township'] ?? ''),
    'street' => (string)($comp['streetNumber']['street'] ?? ''),
    'number' => (string)($comp['streetNumber']['number'] ?? ''),
    'adcode' => (string)($comp['adcode'] ?? ''),
    'citycode' => (string)($comp['citycode'] ?? ''),
]);
