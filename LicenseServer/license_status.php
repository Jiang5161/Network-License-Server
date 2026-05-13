<?php
// license_status.php - 显示许可证服务器状态
header('Content-Type: text/html; charset=utf-8');
$statusFile = 'status.json';
if (!file_exists($statusFile)) {
    echo "<h3>状态文件不存在，请确保 License Server 已启动。</h3>";
    exit;
}
$json = file_get_contents($statusFile);
$data = json_decode($json, true);
if (!$data) {
    echo "<h3>解析状态文件失败。</h3>";
    exit;
}
?>
<!DOCTYPE html>
<html>
<head>
    <title>许可证服务器状态监控</title>
    <style>
        body { font-family: Arial, sans-serif; margin: 20px; }
        table { border-collapse: collapse; width: 100%; margin-bottom: 20px; }
        th, td { border: 1px solid #ccc; padding: 8px; text-align: left; }
        th { background-color: #f2f2f2; }
        .in-use { background-color: #ffdddd; }
        .free { background-color: #ddffdd; }
        .update-time { margin-bottom: 20px; color: #555; }
    </style>
</head>
<body>
    <h1>许可证服务器实时状态</h1>
    <div class="update-time">最后更新: <?php echo htmlspecialchars($data['update_time']); ?></div>
    <?php foreach ($data['licenses'] as $lic): ?>
        <h2>序列号: <?php echo htmlspecialchars($lic['serial']); ?></h2>
        <p>最大并发用户数: <?php echo $lic['max_users']; ?></p>
        <p>当前已使用: 
            <?php 
                $used = 0;
                foreach ($lic['tickets'] as $t) if ($t['in_use']) $used++;
                echo $used;
            ?>
        </p>
        <table>
            <thead>
                <tr><th>槽位</th><th>状态</th><th>PID</th></tr>
            </thead>
            <tbody>
                <?php foreach ($lic['tickets'] as $t): ?>
                    <tr class="<?php echo $t['in_use'] ? 'in-use' : 'free'; ?>">
                        <td><?php echo $t['slot']; ?></td>
                        <td><?php echo $t['in_use'] ? '占用中' : '空闲'; ?></td>
                        <td><?php echo $t['in_use'] ? $t['pid'] : '-'; ?></td>
                    </tr>
                <?php endforeach; ?>
            </tbody>
        </table>
    <?php endforeach; ?>
    <p><em>每15秒自动刷新？你可以手动刷新页面或添加meta刷新。</em></p>
</body>
</html>