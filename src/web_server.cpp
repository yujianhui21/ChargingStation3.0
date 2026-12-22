#include <web_server.h>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

static AsyncWebServer server(80);
AsyncWebSocket ws("/ws"); // 创建WebSocket对象
unsigned long lastTime = 0;
const long interval = 100; // 数据更新间隔(毫秒)

// main_service 函数前置声明：
// 不能 #include <main_service.h> —— 它经 display.h→lvgl_event.h→wifi_service.h 间接引入
// Arduino WebServer.h(nghttp http_parser.h) 的 HTTP_* 枚举，会与 ESPAsyncWebServer.h 冲突，
// 且会把 HTTP_GET 从 0b00000001 变为 0，导致 Web 路由失配
void time_server_setting(const char* poolServerName, long timeOffset, float updateInterval);
void weather_init(String apiKey, String location, String ApiHost);
void weather_request_refresh();

// ===== HTML页面定义 =====
const char index_html[] PROGMEM = R"rawliteral(
    <!DOCTYPE HTML>
    <html>
    <head>
      <meta charset="UTF-8">
      <title>多协议桌面充电站</title>
      <meta name="viewport" content="width=device-width, initial-scale=1" id="viewport-meta">
      <script>
      // 强制手机使用桌面视图
      (function() {
        // 检测是否为移动设备
        function isMobileDevice() {
          return /Android|webOS|iPhone|iPad|iPod|BlackBerry|IEMobile|Opera Mini/i.test(navigator.userAgent)
            || (navigator.userAgent.includes("Mac") && "ontouchend" in document);
        }
        
        // 如果是移动设备，修改viewport
        if (isMobileDevice()) {
          var metaViewport = document.getElementById('viewport-meta');
          // 强制使用固定宽度，禁用缩放
          metaViewport.setAttribute('content', 'width=720, initial-scale=0.5, maximum-scale=0.5, user-scalable=0');
          
          // 添加额外CSS以解决触摸设备上的布局问题
          var style = document.createElement('style');
          style.innerHTML = `
            body { min-width: 720px; }
            .chart-group { 
              min-width: calc(33.33% - 10px); 
            }
            /* 启用触摸滚动 */
            html, body {
              overflow-x: auto;
              -webkit-overflow-scrolling: touch;
            }
          `;
          document.head.appendChild(style);
        }
      })();
      </script>
      <link rel="stylesheet" href="https://use.fontawesome.com/releases/v5.7.2/css/all.css" integrity="sha384-fnmOCqbTlWIlj8LyTjo7mOUStjsKC4pOpQbqyi7RrhN7udi9RwhKkMHpvLbHG9Sr" crossorigin="anonymous">
      <script src="https://cdn.jsdelivr.net/npm/chart.js"></script>
      <style>
        html {
          font-family: Arial, Helvetica, sans-serif;
          text-align: center;
        }
        h1 {
          font-size: 1.8rem;
          color: white;
          margin: 10px 0;             /* 调整上下边距 */
          text-align: left;           /* 文字左对齐 */
        }
        h2 {
          font-size: 0.85rem; /* 稍微减小标题字体从0.9rem到0.85rem */
          margin: 1px 0;      /* 减小上下边距 */
          text-align: left;   /* 标题左对齐 */
          display: flex;
          justify-content: space-between;
          align-items: center;
          padding: 0 5px;
        }
        h3 {
          font-size: 0.95rem;
          margin: 0;                /* 移除外边距 */
          padding: 6px 8px;         /* 增加内边距让文字更居中 */
          border-radius: 10px 10px 10px 10px;
          background-color: #3498db; /* 添加蓝色背景 */
          color: white;             /* 文字改为白色以增加对比度 */
          font-weight: bold;        /* 文字加粗 */
          text-align: center;       /* 文字居中 */
          box-shadow: 0 1px 3px rgba(0,0,0,0.1); /* 添加轻微阴影效果 */
          width: 100%;              /* 确保宽度与图表组相同 */
          box-sizing: border-box;   /* 确保内边距计入宽度 */
          margin-bottom: 6px;       /* 添加与下方内容的间距 */
        }
        .topnav {
          overflow: hidden;
          background-color: #143642;
          display: flex;              /* 使用flex布局 */
          justify-content: space-between; /* 两端对齐 */
          align-items: center;        /* 垂直居中 */
          padding: 0 15px;            /* 左右内边距 */
        }
        .nav-right {
          display: flex;
          align-items: center;
          gap: 15px;
        }
        .dark-mode-button {
          background: none;
          border: none;
          color: white;
          font-size: 1.2rem;
          cursor: pointer;
          padding: 8px;
          border-radius: 50%;
          width: 40px;
          height: 40px;
          display: flex;
          align-items: center;
          justify-content: center;
          background-color: rgba(255,255,255,0.1);
          transition: background-color 0.3s;
        }
        .dark-mode-button:hover {
          background-color: rgba(255,255,255,0.2);
        }
        /* 黑暗模式样式 */
        body.dark-mode {
          background-color: #121212;
          color: #e0e0e0;
        }
        body.dark-mode .chart-group,
        body.dark-mode .main-power-group,
        body.dark-mode .control-panel {
          background-color: #1e1e1e;
          border-color: #333;
        }
        body.dark-mode .card,
        body.dark-mode .horizontal-card {
          background-color: #2d2d2d;
          box-shadow: 1px 1px 6px 0px rgba(0,0,0,.5);
        }
        body.dark-mode h2 {
          color: #e0e0e0;
        }
        body.dark-mode .value-display {
          background-color: #3d3d3d;
          color: #4db8ff;
        }
        body.dark-mode .max-value {
          color: #aaa;
        }
        body.dark-mode .slider {
          background-color: #555;
        }
        body.dark-mode .switch-label {
          color: #ffffff; /* 黑暗模式下开关标签文字改为白色 */
        }
        body {
          margin: 0;
        }
        .content {
          padding: 10px;
          width: 100%;
          margin: 0 auto;
          display: flex;  /* 使用flex布局使图表组横向排列 */
          flex-wrap: wrap; /* 允许在小屏幕上换行 */
          box-sizing: border-box;
          justify-content: center; /* 居中对齐图表组 */
        }
        .chart-group {
          width: calc(33.33% - 10px);
          padding: 6px;
          box-sizing: border-box;
          border: 1px solid #ccc;
          border-radius: 10px;
          margin: 0 5px 8px 5px;
          background-color: #fafafa;
          overflow: hidden;        /* 确保内部元素不会溢出圆角边框 */
        }
        .card {
          background-color: white;
          box-shadow: 1px 1px 6px 0px rgba(140,140,140,.5);
          padding: 2px;  /* 减小内边距从3px到2px */
          margin-bottom: 4px;  /* 减小底部间距从5px到4px */
          border-radius: 10px;  /* 添加圆角 */
        }
        .chart-container {
          width: 100%;
          height: 100px;  /* 减小高度从150px到100px */
          margin: 2px auto;
        }
        .value-display {
          display: inline-block;
          min-width: 60px;
          text-align: center;       /* 数值居中显示 */
          font-weight: bold;
          color: #0066cc;
          background-color: #f0f8ff;
          padding: 2px 6px;
          border-radius: 4px;
          margin: 0 8px;            /* 左右均添加间距 */
        }
        .max-value {
          font-size: 0.75rem;       /* 最大值字体稍小 */
          color: #666;
          font-weight: normal;
          white-space: nowrap;      /* 防止换行 */
        }
        .main-power-group {
          width: calc(100% - 10px);
          padding: 6px;
          box-sizing: border-box;
          border: 1px solid #ccc;
          border-radius: 10px;
          margin: 0 5px 16px 5px; /* 增加底部外边距 */
          background-color: #fafafa;
          overflow: hidden;
        }
        .horizontal-charts {
          display: flex;
          justify-content: space-between;
          gap: 8px; /* 添加间距 */
        }
        .horizontal-card {
          width: calc(33% - 8px); /* 减小宽度从33.33%到33%并考虑间距 */
          background-color: white;
          box-shadow: 1px 1px 6px 0px rgba(140,140,140,.5);
          padding: 2px;
          border-radius: 10px;
        }
        .control-panel {
          width: calc(100% - 10px);
          padding: 12px; /* 增加内边距 */
          box-sizing: border-box;
          border: 1px solid #ccc;
          border-radius: 10px;
          margin: 0 5px 16px 5px;
          background-color: #fafafa;
          overflow: hidden;
        }
        .switches-container {
          padding: 15px 20px; /* 增加内边距 */
        }
        .switch-row {
          display: flex;
          flex-wrap: wrap;
          justify-content: space-around; /* 改为均匀分布 */
          width: 100%;
          gap: 15px; /* 增加间距 */
        }

        /* 修改磁贴样式，使开启和关闭状态区分更明显 */
        .tile {
          display: flex;
          flex-direction: row;
          align-items: center;
          justify-content: center;
          height: 85px; /* 从80px增加到85px */
          width: 100%;
          background-color: #e0e0e0; /* 关闭状态背景色 */
          border-radius: 10px;
          transition: all 0.3s ease;
          box-shadow: 0 2px 5px rgba(0,0,0,0.1);
          padding: 14px; /* 从12px增加到14px */
          box-sizing: border-box;
          text-align: center;
        }

        /* 开启状态样式 - 显著区分颜色 */
        input:checked + .tile {
          background-color: #2196F3; /* 开启状态使用蓝色背景 */
          box-shadow: 0 3px 8px rgba(33, 150, 243, 0.3);
        }

        /* 开启状态下的图标和文字颜色 */
        input:checked + .tile .tile-icon,
        input:checked + .tile .tile-label {
          color: white; /* 开启状态使用白色文字和图标，提高对比度 */
        }

        /* 增大图标尺寸 */
        .tile-icon {
          font-size: 26px; /* 从22px增大到26px */
          margin-right: 12px;
          color: #555; /* 关闭状态下深一点的颜色 */
          transition: all 0.3s ease;
        }

        /* 增大文字尺寸 */
        .tile-label {
          font-weight: 500;
          font-size: 20px; /* 从18px增大到20px */
          color: #444; /* 关闭状态下深一点的颜色 */
          transition: all 0.3s ease;
          line-height: 1.2;
        }

        /* 悬停效果增强 */
        .tile:hover {
          transform: translateY(-3px);
          box-shadow: 0 4px 10px rgba(0,0,0,0.2);
        }

        /* 修复黑暗模式下的一些样式 */
        body.dark-mode .tile {
          background-color: #2d2d2d;
        }

        body.dark-mode .tile-icon,
        body.dark-mode .tile-label {
          color: #aaa;
        }

        body.dark-mode input:checked + .tile {
          background-color: #1976d2;
        }

        /* 响应式调整也需要更新 */
        @media only screen and (max-width: 767px) {
          .tile {
            height: 75px;
            padding: 10px;
          }
          
          .tile-icon {
            font-size: 22px;
          }
          
          .tile-label {
            font-size: 18px;
          }
        }

        .switch-item {
          flex: 1 1 30%;
          min-width: 160px; /* 增加最小宽度以适应水平布局 */
          margin: 10px;
        }

        .switch-item.empty {
          visibility: hidden;
        }

        /* 响应式调整 - 在小屏幕上改为两列 */
        @media (max-width: 768px) {
          .switch-item {
            flex: 1 1 45%; /* 在中等屏幕上两列显示 */
          }
        }

        @media (max-width: 480px) {
          .switch-item {
            flex: 1 1 100%; /* 在小屏幕上单列显示 */
          }
        }

        /* 确保在手机强制桌面视图中布局正确 */
        @media only screen and (max-width: 767px) {
          .tile {
            height: 75px; /* 在小屏幕上进一步减小高度 */
            padding: 10px;
          }
          
          .tile-icon {
            font-size: 22px;
          }
          
          .tile-label {
            font-size: 18px;
          }
        }

        /* 1. 隐藏原生复选框 */
        .tile-switch input[type="checkbox"] {
          display: none; /* 完全隐藏复选框 */
        }

        /* 2. 恢复时间显示样式 */
        .time-display {
          font-size: 1.8rem; /* 与标题相同大小 */
          color: white;
          background-color: rgba(255,255,255,0.1); /* 添加背景框 */
          padding: 5px 15px;
          border-radius: 6px;
          font-weight: normal;
          display: inline-block;
        }

        /* 修改黑暗模式下时间显示的样式 */
        body.dark-mode .time-display {
          background-color: rgba(255,255,255,0.15);
        }

        /* WiFi 信号强度 (RSSI) 显示 */
        .wifi-rssi {
          font-size: 0.9rem;
          color: white;
          background-color: rgba(255,255,255,0.1);
          padding: 5px 12px;
          border-radius: 6px;
          display: inline-block;
        }

        /* 配置按钮 */
        .config-button {
          background: none;
          border: none;
          color: white;
          font-size: 1.2rem;
          cursor: pointer;
          padding: 8px;
          border-radius: 50%;
          width: 40px;
          height: 40px;
          display: flex;
          align-items: center;
          justify-content: center;
          background-color: rgba(255,255,255,0.1);
          transition: background-color 0.3s;
        }
        .config-button:hover {
          background-color: rgba(255,255,255,0.2);
        }

        /* 配置面板 */
        .config-panel {
          width: calc(100% - 10px);
          padding: 12px;
          box-sizing: border-box;
          border: 1px solid #ccc;
          border-radius: 10px;
          margin: 0 5px 16px 5px;
          background-color: #fafafa;
          overflow: hidden;
        }
        .config-body {
          display: none;
          padding: 10px 20px 0 20px;
        }
        .config-body.open {
          display: block;
        }
        .config-row {
          display: flex;
          align-items: center;
          justify-content: space-between;
          gap: 10px;
          margin-bottom: 10px;
        }
        .config-row label {
          flex: 0 0 180px;
          text-align: right;
          font-weight: 500;
          color: #444;
        }
        .config-row input {
          flex: 1;
          padding: 8px 10px;
          border: 1px solid #ccc;
          border-radius: 6px;
          font-size: 0.9rem;
          box-sizing: border-box;
        }
        .config-actions {
          display: flex;
          align-items: center;
          gap: 15px;
          justify-content: flex-end;
          margin-top: 6px;
        }
        .config-save {
          background-color: #3498db;
          color: white;
          border: none;
          padding: 10px 24px;
          border-radius: 8px;
          font-size: 0.95rem;
          cursor: pointer;
          font-weight: bold;
        }
        .config-save:hover {
          background-color: #2980b9;
        }
        .config-status {
          font-size: 0.85rem;
          color: #27ae60;
        }
        .config-tip {
          font-size: 0.75rem;
          color: #999;
          text-align: right;
          margin: 8px 0 0 0;
        }
        /* 黑暗模式下配置面板样式 */
        body.dark-mode .config-panel {
          background-color: #1e1e1e;
          border-color: #333;
        }
        body.dark-mode .config-row label {
          color: #e0e0e0;
        }
        body.dark-mode .config-row input {
          background-color: #2d2d2d;
          border-color: #555;
          color: #e0e0e0;
        }
        body.dark-mode .config-tip {
          color: #aaa;
        }
      </style>
    </head>
    <body>
      <div class="topnav">
        <h1>多协议桌面充电站</h1>
        <div class="nav-right">
          <button id="darkModeToggle" class="dark-mode-button">
            <i class="fas fa-moon"></i>
          </button>
          <button id="configButton" class="config-button" title="配置">
            <i class="fas fa-cog"></i>
          </button>
          <div id="wifiRssi" class="wifi-rssi" title="WiFi 信号强度 (RSSI)">--</div>
          <div id="currentTime" class="time-display">00:00:00</div>
        </div>
      </div>
      <div class="content">
        <!-- 主电源输入图表组 -->
        <div class="main-power-group">
          <h3>主电源输入</h3>
          <div class="horizontal-charts">
            <div class="horizontal-card">
              <h2>电压[V]<span id="voltageValueMain" class="value-display">0.00 V</span></h2>
              <div class="chart-container">
                <canvas id="voltageChartMain"></canvas>
              </div>
            </div>
            <div class="horizontal-card">
              <h2>电流[A]<span id="currentValueMain" class="value-display">0.00 A</span></h2>
              <div class="chart-container">
                <canvas id="currentChartMain"></canvas>
              </div>
            </div>
            <div class="horizontal-card">
              <h2>功率[W]<span id="powerValueMain" class="value-display">0.00 W</span></h2>
              <div class="chart-container">
                <canvas id="powerChartMain"></canvas>
              </div>
            </div>
          </div>
        </div>
        
        <!-- 在主电源输入图表组后添加控制面板 -->
        <div class="control-panel">
          <h3>系统控制</h3>
          <div class="switches-container">
            <!-- 第一行：Type-C 3&2输出，Type-C 1输出，USB-A输出 -->
            <div class="switch-row">
              <div class="switch-item">
                <label class="tile-switch">
                  <input type="checkbox" id="typeC32-switch" checked>
                  <div class="tile">
                    <i class="fas fa-bolt tile-icon"></i>
                    <span class="tile-label">Type-C输出[3&2]</span>
                  </div>
                </label>
              </div>
              <div class="switch-item">
                <label class="tile-switch">
                  <input type="checkbox" id="typeC1-switch" checked>
                  <div class="tile">
                    <i class="fas fa-bolt tile-icon"></i>
                    <span class="tile-label">Type-C输出[1]</span>
                  </div>
                </label>
              </div>
              <div class="switch-item">
                <label class="tile-switch">
                  <input type="checkbox" id="usbA-switch" checked>
                  <div class="tile">
                    <i class="fas fa-plug tile-icon"></i>
                    <span class="tile-label">USB-A输出</span>
                  </div>
                </label>
              </div>
            </div>
            
            <!-- 第二行：散热风扇、风扇温控和充电指示灯 -->
            <div class="switch-row">
              <div class="switch-item">
                <label class="tile-switch">
                  <input type="checkbox" id="fan-switch" checked>
                  <div class="tile">
                    <i class="fas fa-wind tile-icon"></i>
                    <span class="tile-label">散热风扇</span>
                  </div>
                </label>
              </div>
              <div class="switch-item">
                <label class="tile-switch">
                  <input type="checkbox" id="fan-temp-control" checked>
                  <div class="tile">
                    <i class="fas fa-temperature-high tile-icon"></i>
                    <span class="tile-label">风扇温控</span>
                  </div>
                </label>
              </div>
              <div class="switch-item">
                <label class="tile-switch">
                  <input type="checkbox" id="charge-led" checked>
                  <div class="tile">
                    <i class="fas fa-lightbulb tile-icon"></i>
                    <span class="tile-label">充电指示灯</span>
                  </div>
                </label>
              </div>
            </div>
          </div>
        </div>
        
        <!-- 配置面板：天气/时间设置 -->
        <div class="config-panel" id="configPanel">
          <h3>配置</h3>
          <div class="config-body" id="configBody">
            <div class="config-row">
              <label for="cfg-cityCode">城市代码</label>
              <input type="text" id="cfg-cityCode" placeholder="101280101">
            </div>
            <div class="config-row">
              <label for="cfg-qWeatherKey">和风天气 Key</label>
              <input type="text" id="cfg-qWeatherKey" placeholder="你的 API Key">
            </div>
            <div class="config-row">
              <label for="cfg-qWeatherApiHost">API 主机</label>
              <input type="text" id="cfg-qWeatherApiHost" placeholder="devapi.qweather.com">
            </div>
            <div class="config-row">
              <label for="cfg-ntpServer">NTP 服务器</label>
              <input type="text" id="cfg-ntpServer" placeholder="pool.ntp.org">
            </div>
            <div class="config-row">
              <label for="cfg-timeZone">时区</label>
              <input type="number" id="cfg-timeZone" placeholder="8">
            </div>
            <div class="config-row">
              <label for="cfg-syncTime">NTP/天气更新时间[小时]</label>
              <input type="number" id="cfg-syncTime" step="0.5" min="0.5" placeholder="1">
            </div>
            <div class="config-actions">
              <span id="configStatus" class="config-status"></span>
              <button id="configSave" class="config-save">保存配置</button>
            </div>
            <p class="config-tip">保存后立即写入设备并同步时间/天气，无需重新配网。</p>
          </div>
        </div>

        <!-- 第一组图表 -->
        <div class="chart-group">
          <h3>Type-C 输出[3]</h3>
          <div class="card">
            <h2>电压[V]<span id="voltageValue1" class="value-display">0.00 V</span></h2>
            <div class="chart-container">
              <canvas id="voltageChart1"></canvas>
            </div>
          </div>
          <div class="card">
            <h2>电流[A]<span id="currentValue1" class="value-display">0.00 A</span></h2>
            <div class="chart-container">
              <canvas id="currentChart1"></canvas>
            </div>
          </div>
          <div class="card">
            <h2>功率[W]<span id="powerValue1" class="value-display">0.00 W</span></h2>
            <div class="chart-container">
              <canvas id="powerChart1"></canvas>
            </div>
          </div>
        </div>
        
        <!-- 第二组图表 -->
        <div class="chart-group">
          <h3>Type-C 输出[2]</h3>
          <div class="card">
            <h2>电压[V]<span id="voltageValue2" class="value-display">0.00 V</span></h2>
            <div class="chart-container">
              <canvas id="voltageChart2"></canvas>
            </div>
          </div>
          <div class="card">
            <h2>电流[A]<span id="currentValue2" class="value-display">0.00 A</span></h2>
            <div class="chart-container">
              <canvas id="currentChart2"></canvas>
            </div>
          </div>
          <div class="card">
            <h2>功率[W]<span id="powerValue2" class="value-display">0.00 W</span></h2>
            <div class="chart-container">
              <canvas id="powerChart2"></canvas>
            </div>
          </div>
        </div>
        
        <!-- 第三组图表 -->
        <div class="chart-group">
          <h3>Type-C 输出[1]</h3>
          <div class="card">
            <h2>电压[V]<span id="voltageValue3" class="value-display">0.00 V</span></h2>
            <div class="chart-container">
              <canvas id="voltageChart3"></canvas>
            </div>
          </div>
          <div class="card">
            <h2>电流[A]<span id="currentValue3" class="value-display">0.00 A</span></h2>
            <div class="chart-container">
              <canvas id="currentChart3"></canvas>
            </div>
          </div>
          <div class="card">
            <h2>功率[W]<span id="powerValue3" class="value-display">0.00 W</span></h2>
            <div class="chart-container">
              <canvas id="powerChart3"></canvas>
            </div>
          </div>
        </div>
    
        <!-- USB-A OUT4 图表 -->
        <div class="chart-group">
          <h3>USB-A 输出[4]</h3>
          <div class="card">
            <h2>电压[V]<span id="voltageValue4" class="value-display">0.00 V</span></h2>
            <div class="chart-container">
              <canvas id="voltageChart4"></canvas>
            </div>
          </div>
        </div>
    
        <!-- USB-A OUT5 图表 -->
        <div class="chart-group">
          <h3>USB-A 输出[5]</h3>
          <div class="card">
            <h2>电压[V]<span id="voltageValue5" class="value-display">0.00 V</span></h2>
            <div class="chart-container">
              <canvas id="voltageChart5"></canvas>
            </div>
          </div>
        </div>
    
        <!-- 系统温度图表 -->
        <div class="chart-group">
          <h3>系统温度</h3>
          <div class="card">
            <h2>温度[°C]<span id="tempValue" class="value-display">0.0 °C</span></h2>
            <div class="chart-container">
              <canvas id="tempChart"></canvas>
            </div>
          </div>
        </div>
      </div>
      <script>
        // 配置WebSocket连接
        var gateway = `ws://${window.location.hostname}/ws`;
        var websocket;
        
        // 更新时间函数
        function updateClock() {
          const now = new Date();
          const hours = String(now.getHours()).padStart(2, '0');
          const minutes = String(now.getMinutes()).padStart(2, '0');
          const seconds = String(now.getSeconds()).padStart(2, '0');
          document.getElementById('currentTime').textContent = `${hours}:${minutes}:${seconds}`;
        }
    
        // 修改createChartOptions函数，优化高功率显示
        function createChartOptions(maxValue, unit) {
          // 根据单位和最大值动态调整刻度设置
          let tickConfig = {};
          
          if (unit === 'V') {
            // 电压刻度配置
            if (maxValue <= 15) {
              tickConfig = {
                stepSize: 3,  // 每3V一个刻度
                count: 6      // 最多显示6个刻度点
              };
            } else {
              tickConfig = {
                stepSize: 5,  // 每5V一个刻度
                count: 6      // 最多显示6个刻度点
              };
            }
          } else if (unit === 'A') {
            // 电流刻度配置
            if (maxValue <= 5) {
              tickConfig = {
                stepSize: 1,  // 每1A一个刻度
                count: 6      // 最多显示6个刻度点
              };
            } else {
              tickConfig = {
                stepSize: 2,  // 每2A一个刻度
                count: 5      // 最多显示5个刻度点
              };
            }
          } else if (unit === 'W') {
            // 功率刻度配置
            if (maxValue <= 35) {
              tickConfig = {
                stepSize: 7,  // 每7W一个刻度
                count: 6      // 最多显示6个刻度点
              };
            } else if (maxValue <= 125) {
              tickConfig = {
                stepSize: 25, // 每25W一个刻度
                count: 6      // 最多显示6个刻度点
              };
            } else {
              // 特殊处理大功率范围(240W)
              tickConfig = {
                stepSize: 40, // 每40W一个刻度
                count: 6      // 最多显示6个刻度点
              };
            }
          } else if (unit === '°C') {
            // 温度刻度配置
            tickConfig = {
              stepSize: 10,  // 每10°C一个刻度
              count: 7       // 最多显示7个刻度点
            };
          }
          
          // 创建图表配置选项
          return {
            scales: {
              y: {
                beginAtZero: true,
                max: maxValue,
                title: {
                  display: false,  // 不显示y轴单位
                  text: unit,
                  font: {
                    size: 10
                  }
                },
                ticks: {
                  font: {
                    size: 8  // 较小的Y轴标签字体
                  },
                  stepSize: tickConfig.stepSize, // 使用固定步长
                  padding: 5,       // 增加标签内边距
                  callback: function(value) {
                    // 对大数值使用更紧凑的格式
                    if (value === 0) return '0';
                    if (unit === 'W' && value >= 100) {
                      // 功率值大于等于100W时不显示小数位
                      return Math.round(value);
                    } else if (value < 10) {
                      return value.toFixed(1);
                    } else {
                      return Math.round(value);
                    }
                  }
                }
              },
              x: {
                display: false,  // 不显示x轴
                ticks: {
                  font: {
                    size: 9
                  }
                }
              }
            },
            animation: {
              duration: 0
            },
            elements: {
              point: {
                radius: 0,
                hitRadius: 5,
                hoverRadius: 3
              }
            },
            plugins: {
              legend: {
                display: false  // 隐藏图例以节省空间
              },
              tooltip: {
                callbacks: {
                  label: function(context) {
                    // 添加单位到显示值
                    return context.parsed.y + ' ' + unit;
                  }
                }
              }
            },
            responsive: true,
            maintainAspectRatio: false,
            layout: {
              padding: {
                left: 15,    // 增加左侧内边距，为大数值Y轴刻度提供更多空间
                right: 5,    // 保持右侧内边距
                top: 5,      // 顶部边距
                bottom: 5    // 底部边距
              }
            }
          };
        }
    
        // 初始化所有图表数据数组
        var chartGroups = [];
        
        // 为3个图表组创建数据对象
        for (let group = 1; group <= 3; group++) {
          chartGroups[group] = {
            voltage: {
              chart: null,
              data: {
                labels: Array(100).fill(""),
                datasets: [{
                  label: `电压 (V) - 组${group}`,
                  borderColor: 'rgb(255, 99, 132)',  // 红色
                  borderWidth: 2,
                  data: Array(100).fill(0),
                  fill: false,
                  tension: 0.4
                }]
              }
            },
            current: {
              chart: null,
              data: {
                labels: Array(100).fill(""),
                datasets: [{
                  label: `电流 (A) - 组${group}`,
                  borderColor: 'rgb(75, 192, 192)',  // 绿色
                  borderWidth: 2,
                  data: Array(100).fill(0),
                  fill: false,
                  tension: 0.4
                }]
              }
            },
            power: {
              chart: null,
              data: {
                labels: Array(100).fill(""),
                datasets: [{
                  label: `功率 (W) - 组${group}`,
                  borderColor: 'rgb(54, 162, 235)',  // 蓝色
                  borderWidth: 2,
                  data: Array(100).fill(0),
                  fill: false,
                  tension: 0.4
                }]
              }
            }
          };
        }
    
        // 初始化主电源输入图表组数据
        var mainPowerGroup = {
          voltage: {
            chart: null,
            data: {
              labels: Array(100).fill(""),
              datasets: [{
                label: '电压 (V) - 主电源',
                borderColor: 'rgb(255, 99, 132)',  // 红色
                borderWidth: 2,
                data: Array(100).fill(0),
                fill: false,
                tension: 0.4
              }]
            }
          },
          current: {
            chart: null,
            data: {
              labels: Array(100).fill(""),
              datasets: [{
                label: '电流 (A) - 主电源',
                borderColor: 'rgb(75, 192, 192)',  // 绿色
                borderWidth: 2,
                data: Array(100).fill(0),
                fill: false,
                tension: 0.4
              }]
            }
          },
          power: {
            chart: null,
            data: {
              labels: Array(100).fill(""),
              datasets: [{
                label: '功率 (W) - 主电源',
                borderColor: 'rgb(54, 162, 235)',  // 蓝色
                borderWidth: 2,
                data: Array(100).fill(0),
                fill: false,
                tension: 0.4
              }]
            }
          }
        };
    
        // 添加USB-A OUT4电压图表数据
        var usbA4Chart = {
          voltage: {
            chart: null,
            data: {
              labels: Array(100).fill(""),
              datasets: [{
                label: '电压 (V) - USB-A OUT4',
                borderColor: 'rgb(255, 99, 132)',  // 红色
                borderWidth: 2,
                data: Array(100).fill(0),
                fill: false,
                tension: 0.4
              }]
            }
          }
        };
    
        // 添加USB-A OUT5电压图表数据
        var usbA5Chart = {
          voltage: {
            chart: null,
            data: {
              labels: Array(100).fill(""),
              datasets: [{
                label: '电压 (V) - USB-A OUT5',
                borderColor: 'rgb(255, 99, 132)',  // 红色
                borderWidth: 2,
                data: Array(100).fill(0),
                fill: false,
                tension: 0.4
              }]
            }
          }
        };
    
        // 添加系统温度图表数据
        var tempChart = {
          chart: null,
          data: {
            labels: Array(100).fill(""),
            datasets: [{
              label: '温度 (°C)',
              borderColor: 'rgb(255, 159, 64)',  // 橙色
              borderWidth: 2,
              data: Array(100).fill(0),
              fill: false,
              tension: 0.4
            }]
          }
        };
    
        // 连接WebSocket
        function initWebSocket() {
          console.log('正在尝试打开WebSocket连接...');
          websocket = new WebSocket(gateway);
          websocket.onopen = onOpen;
          websocket.onclose = onClose;
          websocket.onmessage = onMessage;
        }
    
        // 在WebSocket连接成功后请求初始开关状态
        function onOpen(event) {
          console.log('WebSocket连接已打开');
          // 连接后立即发送请求获取开关状态
          // (注：此处已不需要手动请求，服务器会自动发送)
        }
    
        function onClose(event) {
          console.log('WebSocket连接已关闭');
          setTimeout(initWebSocket, 2000);
        }
    
        // 修改onMessage函数处理新图表数据
    
        function onMessage(event) {
          var data = JSON.parse(event.data);
          
          // 处理开关状态更新
          if (data.switches) {
            updateSwitchStates(data);
          }

          // 处理天气/时间配置
          // 若用户正在编辑（configDirty）则不再回填，避免连接重连/保存回显覆盖已输入内容
          if (data.config && !configDirty) {
            document.getElementById('cfg-cityCode').value = data.config.cityCode || '';
            document.getElementById('cfg-qWeatherKey').value = data.config.qWeatherKey || '';
            document.getElementById('cfg-qWeatherApiHost').value = data.config.qWeatherApiHost || '';
            document.getElementById('cfg-ntpServer').value = data.config.ntpServer || '';
            document.getElementById('cfg-timeZone').value = data.config.timeZone;
            document.getElementById('cfg-syncTime').value = data.config.syncTime;
          }

          // 处理主电源输入数据
          let mainPowerData = data["mainPower"];
          if (mainPowerData) {
            // 更新电压值显示和图表
            document.getElementById("voltageValueMain").textContent = mainPowerData.voltage.toFixed(3) + " V";
            mainPowerGroup.voltage.data.datasets[0].data.shift();
            mainPowerGroup.voltage.data.datasets[0].data.push(mainPowerData.voltage);
            mainPowerGroup.voltage.data.labels.shift();
            mainPowerGroup.voltage.data.labels.push(data.time);
            mainPowerGroup.voltage.chart.update();
            
            // 更新电流值显示和图表
            document.getElementById("currentValueMain").textContent = mainPowerData.current.toFixed(3) + " A";
            mainPowerGroup.current.data.datasets[0].data.shift();
            mainPowerGroup.current.data.datasets[0].data.push(mainPowerData.current);
            mainPowerGroup.current.data.labels.shift();
            mainPowerGroup.current.data.labels.push(data.time);
            mainPowerGroup.current.chart.update();
            
            // 更新功率值显示和图表
            document.getElementById("powerValueMain").textContent = mainPowerData.power.toFixed(2) + " W";
            mainPowerGroup.power.data.datasets[0].data.shift();
            mainPowerGroup.power.data.datasets[0].data.push(mainPowerData.power);
            mainPowerGroup.power.data.labels.shift();
            mainPowerGroup.power.data.labels.push(data.time);
            mainPowerGroup.power.chart.update();
          }
          
          // 更新所有图表组的数据，每组使用独立的数据
          for (let group = 1; group <= 3; group++) {
            let groupData = data["group" + group]; // 获取当前图表组的数据
            
            if (groupData) {
              // 更新电压值显示和图表
              document.getElementById(`voltageValue${group}`).textContent = groupData.voltage.toFixed(3) + " V";
              chartGroups[group].voltage.data.datasets[0].data.shift();
              chartGroups[group].voltage.data.datasets[0].data.push(groupData.voltage);
              chartGroups[group].voltage.data.labels.shift();
              chartGroups[group].voltage.data.labels.push(data.time);
              chartGroups[group].voltage.chart.update();
              
              // 更新电流值显示和图表
              document.getElementById(`currentValue${group}`).textContent = groupData.current.toFixed(3) + " A";
              chartGroups[group].current.data.datasets[0].data.shift();
              chartGroups[group].current.data.datasets[0].data.push(groupData.current);
              chartGroups[group].current.data.labels.shift();
              chartGroups[group].current.data.labels.push(data.time);
              chartGroups[group].current.chart.update();
              
              // 更新功率值显示和图表
              document.getElementById(`powerValue${group}`).textContent = groupData.power.toFixed(2) + " W";
              chartGroups[group].power.data.datasets[0].data.shift();
              chartGroups[group].power.data.datasets[0].data.push(groupData.power);
              chartGroups[group].power.data.labels.shift();
              chartGroups[group].power.data.labels.push(data.time);
              chartGroups[group].power.chart.update();
            }
          }
          
          // 处理USB-A OUT4电压数据
          let usbA4Data = data["usbA4"];
          if (usbA4Data) {
            document.getElementById("voltageValue4").textContent = usbA4Data.voltage.toFixed(2) + " V";
            usbA4Chart.voltage.data.datasets[0].data.shift();
            usbA4Chart.voltage.data.datasets[0].data.push(usbA4Data.voltage);
            usbA4Chart.voltage.data.labels.shift();
            usbA4Chart.voltage.data.labels.push(data.time);
            usbA4Chart.voltage.chart.update();
          }
          
          // 处理USB-A OUT5电压数据
          let usbA5Data = data["usbA5"];
          if (usbA5Data) {
            document.getElementById("voltageValue5").textContent = usbA5Data.voltage.toFixed(2) + " V";
            usbA5Chart.voltage.data.datasets[0].data.shift();
            usbA5Chart.voltage.data.datasets[0].data.push(usbA5Data.voltage);
            usbA5Chart.voltage.data.labels.shift();
            usbA5Chart.voltage.data.labels.push(data.time);
            usbA5Chart.voltage.chart.update();
          }
          
          // 处理系统温度数据
          let tempData = data["systemTemp"];
          if (tempData) {
            document.getElementById("tempValue").textContent = tempData.toFixed(2) + " °C";
            tempChart.data.datasets[0].data.shift();
            tempChart.data.datasets[0].data.push(tempData);
            tempChart.data.labels.shift();
            tempChart.data.labels.push(data.time);
            tempChart.chart.update();
          }
          
          // 处理WiFi信号强度 (RSSI, dBm；仅在设备已连接WiFi时随帧携带)
          if (data["rssi"] !== undefined) {
            const rssiEl = document.getElementById('wifiRssi');
            const level = data["rssi"] >= -60 ? "强" : (data["rssi"] >= -75 ? "中等" : "弱");
            rssiEl.textContent = data["rssi"] + " dBm";
            rssiEl.style.color = data["rssi"] >= -60 ? "#8bc34a" : (data["rssi"] >= -75 ? "#ffc107" : "#ff5722");
            rssiEl.title = "WiFi 信号强度 (RSSI): " + data["rssi"] + " dBm (" + level + ")";
          }
        }
    
        // 修改updateSwitchStates函数
        function updateSwitchStates(data) {
          if (data.switches) {
            // 更新开关UI状态
            if (data.switches.typeC32 !== undefined) {
              document.getElementById('typeC32-switch').checked = data.switches.typeC32;
            }
            if (data.switches.typeC1 !== undefined) {
              document.getElementById('typeC1-switch').checked = data.switches.typeC1;
            }
            if (data.switches.usbA !== undefined) {
              document.getElementById('usbA-switch').checked = data.switches.usbA;
            }
            if (data.switches.fan !== undefined) {
              document.getElementById('fan-switch').checked = data.switches.fan;
            }
            if (data.switches.fanTemp !== undefined) {
              document.getElementById('fan-temp-control').checked = data.switches.fanTemp;
            }
            if (data.switches.chargeLed !== undefined) {
              document.getElementById('charge-led').checked = data.switches.chargeLed;
            }
          }
        }

        // 初始化所有图表
        function initCharts() {
          // 初始化主电源输入图表
          mainPowerGroup.voltage.chart = new Chart(
            document.getElementById("voltageChartMain").getContext('2d'), {
              type: 'line',
              data: mainPowerGroup.voltage.data,
              options: createChartOptions(30, 'V')  // 30V上限
            }
          );
          
          mainPowerGroup.current.chart = new Chart(
            document.getElementById("currentChartMain").getContext('2d'), {
              type: 'line',
              data: mainPowerGroup.current.data,
              options: createChartOptions(20, 'A')  // 20A上限
            }
          );
          
          mainPowerGroup.power.chart = new Chart(
            document.getElementById("powerChartMain").getContext('2d'), {
              type: 'line',
              data: mainPowerGroup.power.data,
              options: createChartOptions(240, 'W')  // 240W上限
            }
          );
    
          for (let group = 1; group <= 3; group++) {
            // 初始化电压图表 - 第一组改为15V，其他保持25V
            const voltageMax = group === 1 ? 15 : 25;
            chartGroups[group].voltage.chart = new Chart(
              document.getElementById(`voltageChart${group}`).getContext('2d'), {
                type: 'line',
                data: chartGroups[group].voltage.data,
                options: createChartOptions(voltageMax, 'V')
              }
            );
            
            // 初始化电流图表 - 第一组改为5A，其他改为8A
            const currentMax = group === 1 ? 5 : 8;
            chartGroups[group].current.chart = new Chart(
              document.getElementById(`currentChart${group}`).getContext('2d'), {
                type: 'line',
                data: chartGroups[group].current.data,
                options: createChartOptions(currentMax, 'A')
              }
            );
            
            // 初始化功率图表 - 第一组改为35W，其他保持125W
            const powerMax = group === 1 ? 35 : 125;
            chartGroups[group].power.chart = new Chart(
              document.getElementById(`powerChart${group}`).getContext('2d'), {
                type: 'line',
                data: chartGroups[group].power.data,
                options: createChartOptions(powerMax, 'W')
              }
            );
          }
    
          // 初始化USB-A OUT4电压图表
          usbA4Chart.voltage.chart = new Chart(
            document.getElementById("voltageChart4").getContext('2d'), {
              type: 'line',
              data: usbA4Chart.voltage.data,
              options: createChartOptions(15, 'V')  // 15V上限
            }
          );
          
          // 初始化USB-A OUT5电压图表
          usbA5Chart.voltage.chart = new Chart(
            document.getElementById("voltageChart5").getContext('2d'), {
              type: 'line',
              data: usbA5Chart.voltage.data,
              options: createChartOptions(15, 'V')  // 15V上限
            }
          );
          
          // 初始化系统温度图表
          tempChart.chart = new Chart(
            document.getElementById("tempChart").getContext('2d'), {
              type: 'line',
              data: tempChart.data,
              options: createChartOptions(60, '°C')  // 60°C上限
            }
          );
        }

        // 切换黑暗模式
        function toggleDarkMode() {
          const body = document.body;
          const isDarkMode = body.classList.toggle('dark-mode');
          const darkModeButton = document.getElementById('darkModeToggle');
          
          // 更新图标
          if (isDarkMode) {
            darkModeButton.innerHTML = '<i class="fas fa-sun"></i>';
          } else {
            darkModeButton.innerHTML = '<i class="fas fa-moon"></i>';
          }
          
          // 保存偏好设置
          localStorage.setItem('darkMode', isDarkMode ? 'enabled' : 'disabled');
          
          // 更新图表主题颜色
          updateChartsTheme(isDarkMode);
        }

        // 更新图表主题颜色
        function updateChartsTheme(isDarkMode) {
          const gridColor = isDarkMode ? 'rgba(255, 255, 255, 0.1)' : 'rgba(0, 0, 0, 0.1)';
          const textColor = isDarkMode ? '#e0e0e0' : '#666';
          
          // 更新所有图表的主题
          const charts = [
            mainPowerGroup.voltage.chart, mainPowerGroup.current.chart, mainPowerGroup.power.chart,
            ...Object.values(chartGroups).flatMap(group => [group.voltage.chart, group.current.chart, group.power.chart]),
            usbA4Chart.voltage.chart, usbA5Chart.voltage.chart, tempChart.chart
          ];
          
          charts.forEach(chart => {
            if (chart) {
              chart.options.scales.y.grid.color = gridColor;
              chart.options.scales.y.ticks.color = textColor;
              chart.update();
            }
          });
        }

        // 初始化主题
        function initTheme() {
          const savedTheme = localStorage.getItem('darkMode');
          if (savedTheme === 'enabled') {
            document.body.classList.add('dark-mode');
            document.getElementById('darkModeToggle').innerHTML = '<i class="fas fa-sun"></i>';
            updateChartsTheme(true);
          }
        }
    
        // 在页面加载后，初始化开关事件监听器
        function initSwitches() {
          // 获取所有开关元素
          const typeC32Switch = document.getElementById('typeC32-switch');
          const typeC1Switch = document.getElementById('typeC1-switch');
          const usbASwitch = document.getElementById('usbA-switch');
          const fanSwitch = document.getElementById('fan-switch');
          const fanTempControl = document.getElementById('fan-temp-control');
          const chargeLed = document.getElementById('charge-led');
          
          // 添加事件监听器
          typeC32Switch.addEventListener('change', function() {
            sendSwitchState('typeC32', this.checked);
          });
          
          typeC1Switch.addEventListener('change', function() {
            sendSwitchState('typeC1', this.checked);
          });
          
          usbASwitch.addEventListener('change', function() {
            sendSwitchState('usbA', this.checked);
          });
          
          fanSwitch.addEventListener('change', function() {
            sendSwitchState('fan', this.checked);
          });
          
          fanTempControl.addEventListener('change', function() {
            sendSwitchState('fanTemp', this.checked);
          });
          
          chargeLed.addEventListener('change', function() {
            sendSwitchState('chargeLed', this.checked);
          });
        }
    
        // 发送开关状态到服务器
        function sendSwitchState(switchType, isOn) {
          if (websocket.readyState === WebSocket.OPEN) {
            const data = {
              action: 'switch',
              type: switchType,
              state: isOn
            };
            websocket.send(JSON.stringify(data));
            console.log(`发送开关状态: ${switchType} = ${isOn}`);
          } else {
            console.log('WebSocket未连接，无法发送开关状态');
          }
        }
    
        // 用户是否正在编辑配置字段（防止配置推送/重连覆盖已输入内容）
        var configDirty = false;

        // 展开/收起配置面板
        function toggleConfigPanel() {
          const body = document.getElementById('configBody');
          const panel = document.getElementById('configPanel');
          body.classList.toggle('open');
          if (body.classList.contains('open')) {
            panel.scrollIntoView({ behavior: 'smooth', block: 'start' });
          }
        }

        // 配置保存状态提示
        function showConfigStatus(text, isError) {
          const status = document.getElementById('configStatus');
          status.textContent = text;
          status.style.color = isError ? '#e74c3c' : '#27ae60';
          setTimeout(function() { status.textContent = ''; }, 4000);
        }

        // 发送配置到设备
        function saveConfig() {
          if (websocket.readyState !== WebSocket.OPEN) {
            showConfigStatus('WebSocket 未连接', true);
            return;
          }
          let timeZone = parseInt(document.getElementById('cfg-timeZone').value, 10);
          let syncTime = parseFloat(document.getElementById('cfg-syncTime').value);
          if (isNaN(timeZone)) timeZone = 8;
          if (isNaN(syncTime) || syncTime <= 0) syncTime = 1;
          const data = {
            action: 'config',
            cityCode: document.getElementById('cfg-cityCode').value.trim(),
            qWeatherKey: document.getElementById('cfg-qWeatherKey').value.trim(),
            qWeatherApiHost: document.getElementById('cfg-qWeatherApiHost').value.trim(),
            ntpServer: document.getElementById('cfg-ntpServer').value.trim(),
            timeZone: timeZone,
            syncTime: syncTime
          };
          websocket.send(JSON.stringify(data));
          // 已提交：清除编辑态，允许设备回传的规范化配置（以及重连回显）刷新输入框
          configDirty = false;
          showConfigStatus('已保存，正在同步时间/天气…');
        }

        // 页面加载时初始化
        window.addEventListener('load', function() {
          // 初始化时间并设置定时更新
          updateClock();
          setInterval(updateClock, 1000);

          // 控件初始化先行：即使 Chart.js CDN 加载失败（原实现 initCharts 抛异常会
          // 中断整个 load 回调，导致开关/WebSocket/配置全部不可用），控制面板仍可用
          // 开关初始化
          initSwitches();

          // 配置面板初始化
          document.getElementById('configButton').addEventListener('click', toggleConfigPanel);
          document.getElementById('configSave').addEventListener('click', saveConfig);
          // 编辑任一配置字段即标记 dirty，此后配置推送不再覆盖输入框
          document.querySelectorAll('#configBody input').forEach(function(input) {
            input.addEventListener('input', function() { configDirty = true; });
          });

          // WebSocket初始化
          initWebSocket();

          // 黑暗模式按钮只绑定一次（原实现绑定两次，一次点击 toggle 两次互相抵消，审查 L1）
          document.getElementById('darkModeToggle').addEventListener('click', toggleDarkMode);

          // 先创建图表，再应用保存的暗色主题：updateChartsTheme 需要 chart 已存在，
          // 否则 localStorage=dark 时刷新页面图表仍用默认浅色网格（复核 L1）
          try {
            initCharts();
          } catch (e) {
            console.error('图表初始化失败（Chart.js 未加载？）:', e);
          }
          initTheme();   // 只调用一次；图表创建后按保存主题着色（图表失败时仍有空值守卫）
        });
      </script>
    </body>
    </html>
    )rawliteral";
    
    // ===== 开关控制函数 =====
    // Type-C32输出控制
    void setTypeC32Output(bool enabled) {
      USBC32_Switch = enabled;
      Serial.print("Type-C32输出: ");
      Serial.println(enabled ? "开启" : "关闭");
      if(enabled == true)
      {
        USBC32_ON();
        lv_obj_add_state(ui_USBC32Switch, LV_STATE_CHECKED);
        save_USBC_setting();
      }
      else
      {
        USBC32_OFF();
        lv_obj_clear_state(ui_USBC32Switch, LV_STATE_CHECKED);
        save_USBC_setting();
      }
    }

    // Type-C1输出控制
    void setTypeC1Output(bool enabled) {
      USBC1_Switch = enabled;
      Serial.print("Type-C1输出: ");
      Serial.println(enabled ? "开启" : "关闭");
      if(enabled == true)
      {
        USBC1_ON();
        lv_obj_add_state(ui_USBC1Switch, LV_STATE_CHECKED);
        save_USBC_setting();
      }
      else
      {
        USBC1_OFF();
        lv_obj_clear_state(ui_USBC1Switch, LV_STATE_CHECKED);
        save_USBC_setting();
      }
    }
    
    // USB-A输出控制
    void setUSBAOutput(bool enabled) {
      USBA_Switch = enabled;
      Serial.print("USB-A输出: ");
      Serial.println(enabled ? "开启" : "关闭");
      if(enabled == true)
      {
        USBA_ON();
        lv_obj_add_state(ui_USBASwitch, LV_STATE_CHECKED);
        save_USBA_setting();
      }
      else
      {
        USBA_OFF();
        lv_obj_clear_state(ui_USBASwitch, LV_STATE_CHECKED);
        save_USBA_setting();
      }
    }
    
    // 散热风扇控制
    void setFan(bool enabled) {
      fan_switch = enabled;
      Serial.print("散热风扇: ");
      Serial.println(enabled ? "开启" : "关闭");
      if(enabled == true)
      {
        lv_obj_add_state(ui_FanSwitch, LV_STATE_CHECKED);
        FAN_ON();
        save_setting();
      }
      else
      {
        lv_obj_clear_state(ui_FanSwitch, LV_STATE_CHECKED);
        FAN_OFF();
        save_setting();
      }
    }
    
    // 风扇温控功能
    void setFanTempControl(bool enabled) {
      tempcontrol_fan = enabled;
      Serial.print("风扇温控: ");
      Serial.println(enabled ? "开启" : "关闭");
      if(enabled == true)
      {
        lv_obj_add_state(ui_ThermometerControl, LV_STATE_CHECKED);
        tempcontrol_fan = true;
        save_advanced_setting();
      }
      else
      {
        lv_obj_clear_state(ui_ThermometerControl, LV_STATE_CHECKED);
        tempcontrol_fan = false;
        save_advanced_setting();
      }
    }
    
    // 充电指示灯控制
    void setChargeLed(bool enabled) {
      led_enabled = enabled;
      Serial.print("充电指示灯: ");
      Serial.println(enabled ? "开启" : "关闭");
      if(enabled == true)
      {
        lv_obj_add_state(ui_LEDControl, LV_STATE_CHECKED);
        led_enabled = true;
        save_advanced_setting();
      }
      else
      {
        lv_obj_clear_state(ui_LEDControl, LV_STATE_CHECKED);
        led_enabled = false;
        save_advanced_setting();
      }
    }
    
    // 构建 6 键开关状态对象（单一来源：WS 广播与 REST /api/* 响应共用）
    // 注：ArduinoJson 7 的 .to<JsonObject>() 返回右值，故按值传参（轻量句柄）
    void buildSwitchesJson(JsonObject switches) {
      switches["typeC32"] = USBC32_Switch;
      switches["typeC1"] = USBC1_Switch;
      switches["usbA"] = USBA_Switch;
      switches["fan"] = fan_switch;
      switches["fanTemp"] = tempcontrol_fan;
      switches["chargeLed"] = led_enabled;
    }

    // 发送所有开关状态（可指定特定客户端或发送给所有客户端）
    void sendSwitchStates(AsyncWebSocketClient *client) {
      // 创建包含开关状态的JSON文档
      JsonDocument doc;

      buildSwitchesJson(doc["switches"].to<JsonObject>());
      
      // 将JSON文档序列化为字符串
      String jsonString;
      serializeJson(doc, jsonString);
      
      // 如果指定了客户端，则只发送给该客户端
      // 否则发送给所有连接的客户端
      if (client) {
        client->text(jsonString);
        Serial.printf("发送开关状态到客户端 #%u\n", client->id());
      } else if (ws.count() > 0) {
        ws.textAll(jsonString);
        Serial.println("发送开关状态到所有客户端");
      }
    }

    // 发送天气/时间配置（可指定特定客户端或发送给所有客户端）
    void sendConfig(AsyncWebSocketClient *client) {
      JsonDocument doc;

      JsonObject cfg = doc["config"].to<JsonObject>();
      cfg["cityCode"] = CityCode;
      cfg["qWeatherKey"] = qWeather_Key;
      cfg["qWeatherApiHost"] = qWeather_ApiHost;
      cfg["timeZone"] = TimeZone;
      cfg["ntpServer"] = NTPServer;
      cfg["syncTime"] = SyncTime;

      // 将JSON文档序列化为字符串
      String jsonString;
      serializeJson(doc, jsonString);

      // 如果指定了客户端，则只发送给该客户端
      // 否则发送给所有连接的客户端
      if (client) {
        client->text(jsonString);
      } else if (ws.count() > 0) {
        ws.textAll(jsonString);
      }
    }
    
    // ===== 开关状态控制函数 =====

    // 6 键开关分派表（单一来源：REST 白名单校验与类型→setter 分派共用，
    // 取代原先散落在 setSwitch/handleWebSocketMessage 中的两份 if/else 副本）
    typedef void (*SwitchSetterFn)(bool);
    struct SwitchBinding {
      const char *key;
      SwitchSetterFn set;
    };
    static const SwitchBinding kSwitchTable[6] = {
      {"typeC32", setTypeC32Output},
      {"typeC1", setTypeC1Output},
      {"usbA", setUSBAOutput},
      {"fan", setFan},
      {"fanTemp", setFanTempControl},
      {"chargeLed", setChargeLed},
    };

    // 按 6 键之一查找绑定；未知类型（含 typo，如历史 bug "typeC31"）返回 nullptr
    static const SwitchBinding *findSwitchBinding(const char *key) {
      for (int i = 0; i < 6; i++) {
        if (strcmp(key, kSwitchTable[i].key) == 0) return &kSwitchTable[i];
      }
      return nullptr;
    }

    // JSON state 类型安全解析（契约：仅 true/"1" → 开；false/"0"/其余 → 关，安全方向）。
    // 原 .as<bool>() 对字符串/数组/对象走 ArduinoJson asBoolean 的 default 分支返回 true，
    // {"state":"false"} 会反向打开输出。缺失/数字/数组/对象一律按关。
    static bool apiParseStateJson(JsonVariantConst v)
    {
      if (v.is<bool>()) return v.as<bool>();
      if (v.is<const char*>())
      {
        String s = v.as<String>();
        return (s == "1" || s == "true");
      }
      return false;
    }

    // 按类型执行开关设置（未知类型静默忽略，保持原 setSwitch 语义）
    static void applySwitchByType(const char *type, bool state) {
      const SwitchBinding *b = findSwitchBinding(type);
      if (b) b->set(state);
    }

    // 切换指定开关的状态（开->关 或 关->开）
    void toggleSwitch(const String& switchType) {
      if (switchType == "typeC32") {
        setTypeC32Output(!USBC32_Switch);
      } 
      else if( switchType == "typeC1") {
        setTypeC1Output(!USBC1_Switch);
      }
      else if (switchType == "usbA") {
        setUSBAOutput(!USBA_Switch);
      } 
      else if (switchType == "fan") {
        setFan(!fan_switch);
      } 
      else if (switchType == "fanTemp") {
        setFanTempControl(!tempcontrol_fan);
      } 
      else if (switchType == "chargeLed") {
        setChargeLed(!led_enabled);
      }
      
      // 发送更新后的状态
      sendSwitchStates();
    }
    
    // 直接设置指定开关为特定状态
    void setSwitch(const String& switchType, bool state) {
      applySwitchByType(switchType.c_str(), state);

      // 发送更新后的状态
      sendSwitchStates();
    }
    
    //切换某个开关状态：
    //toggleSwitch("typeC");    // 切换Type-C输出开关状态
    //toggleSwitch("usbA");     // 切换USB-A输出开关状态
    //设置某个开关为特定状态：
    //setSwitch("fan", true);   // 打开散热风扇
    //setSwitch("fanTemp", false); // 关闭风扇温控
    //同时设置所有开关：
    //setAllSwitches(true);     // 打开所有开关
    //setAllSwitches(false);    // 关闭所有开关
    
    // 同时设置所有开关的状态
    void setAllSwitches(bool state) {
      setTypeC32Output(state);
      setTypeC1Output(state);
      setUSBAOutput(state);
      setFan(state);
      setFanTempControl(state);
      setChargeLed(state);
      
      // 发送更新后的状态
      sendSwitchStates();
    }
    
    // =====================================================================
    // ===== REST /api/* 端点（契约: docs/api.md v1.0） =====
    // 任务安全：ESPAsyncWebServer handler 运行在 LwIP/tcpip 任务，而
    // setTypeXOutput() 触碰 LVGL（12 处 lv_obj_*）与 NVS 句柄（flash.cpp），
    // 必须在 Arduino 主循环任务执行——REST/WS 写请求一律入命令队列，
    // 由 web_server_run()（主循环任务）消费执行。
    // 响应所有权：JSON 响应体（<1KB）序列化为 String 后发送，
    // AsyncBasicResponse 会把内容拷贝进响应对象（逐请求独立所有权）。
    // 不用静态缓冲 + (uint8_t*, len) 重载：该重载创建 AsyncProgmemResponse，
    // 仅保存缓冲指针，ACK 阶段才读取——静态缓冲会被后续请求覆盖，
    // 导致先前响应发出错误内容（审查 M1）。
    // =====================================================================

    #define API_CONTRACT_VERSION "1.0"
    #define API_DOC_URL "https://github.com/yujianhui21/ChargingStation3.0/blob/main/docs/api.md"

    // ===== REST/WS 命令队列（tcpip 任务入队 → 主循环 web_server_run 消费） =====
    // 写路径统一收敛：REST 与 WebSocket 的开关/配置全部入队，由主循环独占执行
    // （LVGL/NVS/NTP/Weather 安全）。WS 迁移即 TODOS.md T-002。
    struct WebCommand {
      char type[16];   // 6 键之一，或 "reboot" / "reset" / "config"
      bool state;
      char arg[176];   // config：紧凑 JSON（{"c","k","h","n","t","s"}）；其他类型不使用
    };
    static QueueHandle_t s_cmdQueue = nullptr;

    // 入队（HTTP handler / WS 回调，均 tcpip 上下文调用）；队列满返回 false
    static bool apiEnqueueCommand(const char *type, bool state, const char *arg = nullptr)
    {
      if (!s_cmdQueue) return false;
      WebCommand cmd;
      strncpy(cmd.type, type, sizeof(cmd.type) - 1);
      cmd.type[sizeof(cmd.type) - 1] = '\0';
      cmd.state = state;
      cmd.arg[0] = '\0';
      if (arg != nullptr)
      {
        strncpy(cmd.arg, arg, sizeof(cmd.arg) - 1);
        cmd.arg[sizeof(cmd.arg) - 1] = '\0';
      }
      return xQueueSend(s_cmdQueue, &cmd, 0) == pdTRUE;
    }

    // 消费并执行（web_server_run() / Arduino 主循环任务调用）
    static void webServerDrainCommands()
    {
      if (!s_cmdQueue) return;
      WebCommand cmd;
      while (xQueueReceive(s_cmdQueue, &cmd, 0) == pdTRUE)
      {
        if (strcmp(cmd.type, "reboot") == 0)
        {
          Serial.println(F("[REST] 执行重启（300ms 响应 flush 后 ESP.restart）"));
          delay(300);
          ESP.restart();
        }
        else if (strcmp(cmd.type, "reset") == 0)
        {
          // 先落盘 pending 标志再重启：启动时（main.cpp setup）擦除全部 NVS 并自动配网
          save_factory_reset_pending(true);
          Serial.println(F("[REST] 执行出厂重置（下次启动擦除全部 NVS，自动进入配网门户）"));
          delay(300);
          ESP.restart();
        }
        else if (strcmp(cmd.type, "config") == 0)
        {
          // WS/网页配置：主循环解析 arg 并应用。原实现在 tcpip 任务直接改全局 String/
          // NVS/NTPClient/Weather，与主循环渲染、NVS 写入及 NetWorker 的 NTP/天气
          // 阻塞调用并发（T-002 竞态窗口）
          JsonDocument cdoc;
          DeserializationError e = deserializeJson(cdoc, cmd.arg);
          if (!e)
          {
            if (!cdoc["c"].isNull()) CityCode           = cdoc["c"].as<String>();
            if (!cdoc["k"].isNull()) qWeather_Key       = cdoc["k"].as<String>();
            if (!cdoc["h"].isNull()) qWeather_ApiHost   = cdoc["h"].as<String>();
            if (!cdoc["t"].isNull()) TimeZone           = cdoc["t"].as<uint8_t>();
            if (!cdoc["n"].isNull()) NTPServer          = cdoc["n"].as<String>();
            if (!cdoc["s"].isNull()) SyncTime           = cdoc["s"].as<float>();
            // 持久化到 NVS 并立即生效（主循环上下文，LVGL/NVS 安全）
            save_web_config();
            time_server_setting(NTPServer.c_str(), TimeZone, SyncTime);
            weather_init(qWeather_Key, CityCode, qWeather_ApiHost);
            weather_request_refresh();
            // 回传最新配置给所有客户端，便于界面回显
            sendConfig();
          }
          else
          {
            Serial.println(F("[WS] config 队列项解析失败，忽略"));
          }
        }
        else
        {
          // 6 路开关：主循环任务上下文 → LVGL / NVS 安全
          applySwitchByType(cmd.type, cmd.state);
          // 写完成后向所有 WebSocket 客户端广播（REST/WS 统一；原 REST 路径漏广播，
          // 仪表盘经 REST 改开关后长期显示旧状态）
          sendSwitchStates();
        }
      }
    }

    // ===== Per 源 IP 限流（契约：写 ≤5/s，读 ≤10/s） =====
    // 所有 HTTP handler 同处 LwIP 任务 → 单线程访问，无需加锁
    #define API_RATE_WRITE_PER_S 5
    #define API_RATE_READ_PER_S 10
    #define API_RATE_SLOTS 8
    struct ApiRateSlot {
      uint32_t ip;
      uint32_t windowStart;
      uint8_t writeCount;
      uint8_t readCount;
    };
    static ApiRateSlot s_rateSlots[API_RATE_SLOTS];

    static bool apiRateLimitOk(AsyncWebServerRequest *req, bool isWrite)
    {
      IPAddress ip = req->client()->remoteIP();
      uint32_t ipKey = (uint32_t)ip[0] | ((uint32_t)ip[1] << 8) |
                       ((uint32_t)ip[2] << 16) | ((uint32_t)ip[3] << 24);
      uint32_t now = millis();
      int idx = -1;
      for (int i = 0; i < API_RATE_SLOTS; i++)
      {
        if (s_rateSlots[i].ip == ipKey) { idx = i; break; }
      }
      if (idx < 0)
      {
        // 无该 IP 槽位：复用空闲槽；全满则复用窗口最旧的
        for (int i = 0; i < API_RATE_SLOTS; i++)
        {
          if (s_rateSlots[i].ip == 0) { idx = i; break; }
        }
        if (idx < 0)
        {
          idx = 0;
          for (int i = 1; i < API_RATE_SLOTS; i++)
          {
            if (s_rateSlots[i].windowStart < s_rateSlots[idx].windowStart) idx = i;
          }
        }
        s_rateSlots[idx].ip = ipKey;
        // 新 IP 接管槽位：重置窗口与计数（否则继承旧 IP 的计数，旧窗口未满时
        // 新客户端首请求即可能误 429，审查 L6）
        s_rateSlots[idx].windowStart = now;
        s_rateSlots[idx].writeCount = 0;
        s_rateSlots[idx].readCount = 0;
      }
      if (now - s_rateSlots[idx].windowStart >= 1000)
      {
        s_rateSlots[idx].windowStart = now;
        s_rateSlots[idx].writeCount = 0;
        s_rateSlots[idx].readCount = 0;
      }
      if (isWrite)
      {
        s_rateSlots[idx].writeCount++;
        return s_rateSlots[idx].writeCount <= API_RATE_WRITE_PER_S;
      }
      s_rateSlots[idx].readCount++;
      return s_rateSlots[idx].readCount <= API_RATE_READ_PER_S;
    }

    // ===== 请求日志（契约：每条 REST 请求一行串口日志；写操作另记 type+state） =====
    static void apiLogRequest(AsyncWebServerRequest *req)
    {
      Serial.printf("[REST] %s %s (来自 %s)\n",
                    (req->method() == HTTP_GET) ? "GET" : "POST",
                    req->url().c_str(),
                    req->client()->remoteIP().toString().c_str());
    }

    // ===== 路由精确匹配 =====
    // /api 以 GET 前缀处理器注册（canHandle 做 startsWith 匹配），未知 GET /api/xxx
    // 会被吞掉并返回 200 索引而非契约的 404（审查 M9）。各 handler 先校验路径
    // （去掉 query string 后）与预期完全一致，不一致按契约返回 404 信封。
    static bool apiPathIs(AsyncWebServerRequest *req, const char *expected)
    {
      String url = req->url();
      int q = url.indexOf('?');
      if (q >= 0) url = url.substring(0, q);
      return url == String(expected);
    }

    // ===== 统一错误信封（契约：{"error":{code,message,param,doc}}） =====
    static void apiSendError(AsyncWebServerRequest *req, int httpCode,
                             const char *code, const char *message, const char *param)
    {
      static JsonDocument doc;
      doc.clear();
      JsonObject err = doc["error"].to<JsonObject>();
      err["code"] = code;
      err["message"] = message;
      if (param) err["param"] = param;
      err["doc"] = API_DOC_URL;
      // 序列化为 String：AsyncBasicResponse 构造时拷贝内容（逐响应独立所有权），
      // 避免静态缓冲被后续请求覆盖（原 (uint8_t*,len) 重载仅保存指针，ACK 阶段才读取）
      String jsonString;
      serializeJson(doc, jsonString);
      AsyncBasicResponse *resp = new AsyncBasicResponse(httpCode, "application/json", jsonString.c_str());
      if (httpCode == 429)
      {
        resp->addHeader("Retry-After", "1");
      }
      req->send(resp);  // 框架在响应发送完成后负责释放 resp
    }

    // ===== GET /api/status —— 开关状态 + 功率/温度超集（插件 30s 轮询） =====
    static void apiHandleStatus(AsyncWebServerRequest *req)
    {
      apiLogRequest(req);
      if (!apiPathIs(req, "/api/status"))
      {
        return apiSendError(req, 404, "not_found", "no such API", "path");
      }
      if (!apiRateLimitOk(req, false))
      {
        return apiSendError(req, 429, "rate_limited",
                            "read rate limit exceeded (10/s); retry after 1s", nullptr);
      }
      static JsonDocument doc;
      doc.clear();
      buildSwitchesJson(doc["switches"].to<JsonObject>());
      doc["powerW"] = ina219_get_power();         // 与 WS mainPower.power 同源（瓦特）
      doc["temperatureC"] = adc_get_temperature(); // 与 WS systemTemp 同源（摄氏度）
      doc["ready"] = sensors_ready;               // true 前 powerW/temperatureC 为种子值
      JsonObject mainPower = doc["mainPower"].to<JsonObject>();
      mainPower["voltage"] = ina219_get_voltage();
      mainPower["current"] = ina219_get_current();
      mainPower["power"] = ina219_get_power();
      // 与 WS 帧同构的 group 编号反转：group1=INA3221 ch3, group2=ch2, group3=ch1
      const char *groupKeys[3] = {"group1", "group2", "group3"};
      for (int i = 0; i < 3; i++)
      {
        int ch = 4 - (i + 1);
        JsonObject g = doc[groupKeys[i]].to<JsonObject>();
        g["voltage"] = ina3221_get_voltage(ch);
        g["current"] = ina3221_get_current(ch);
        g["power"] = ina3221_get_power(ch);
      }
      doc["usbA4"]["voltage"] = adc_get_voltage0();
      doc["usbA5"]["voltage"] = adc_get_voltage1();
      doc["systemTemp"] = adc_get_temperature();
      // WiFi 信号强度 (RSSI, dBm 负值)：仅已连接 WiFi 时存在（与 WS 传感器帧同构）
      if (WiFi.status() == WL_CONNECTED)
      {
        doc["rssi"] = WiFi.RSSI();
      }
      // NTC 采样故障标志（附加字段，契约只增不改）：true 时温度读数不可信
      doc["ntcFault"] = ntc_fault;
      // 项目自身的 WiFi 配置（启动时从 NVS 加载或门户保存后的 RAM 值）是否非空。
      // 诊断用附加字段：false 表示仅可能依赖 ESP32 驱动凭据，进一次配网门户
      //（wm.resetSettings）或清驱动后会丢失自动回连
      doc["wifiProvisioned"] = strlen(wifisetting.sta_ssid) > 0;
      String jsonString;
      serializeJson(doc, jsonString);
      req->send(200, "application/json", jsonString);
    }

    // ===== GET /api/info —— 设备身份（name/model/fw/mac/ports） =====
    static void apiHandleInfo(AsyncWebServerRequest *req)
    {
      apiLogRequest(req);
      if (!apiPathIs(req, "/api/info"))
      {
        return apiSendError(req, 404, "not_found", "no such API", "path");
      }
      if (!apiRateLimitOk(req, false))
      {
        return apiSendError(req, 429, "rate_limited",
                            "read rate limit exceeded (10/s); retry after 1s", nullptr);
      }
      static JsonDocument doc;
      doc.clear();
      doc["name"] = "多协议桌面充电站3.0";
      doc["model"] = "CS-3.0";
      doc["deviceType"] = "充电站";
      doc["fw"] = FIRMWARE_VERSION;
      doc["contract"] = API_CONTRACT_VERSION;
      doc["mac"] = WiFi.macAddress();
      JsonObject ports = doc["ports"].to<JsonObject>();
      ports["typeC32"]["name"] = "USB-C 3.2 (20W) 输出";
      ports["typeC1"]["name"] = "USB-C 1 输出";
      JsonObject usbA = ports["usbA"].to<JsonObject>();
      usbA["name"] = "USB-A 5V 输出";
      JsonArray usbA_sensors = usbA["sensors"].to<JsonArray>();
      usbA_sensors.add("usbA4");
      usbA_sensors.add("usbA5");
      ports["fan"]["name"] = "散热风扇";
      ports["fanTemp"]["name"] = "风扇温控";
      ports["chargeLed"]["name"] = "充电指示灯";
      doc["powerW"] = ina219_get_power();
      doc["temperatureC"] = adc_get_temperature();
      // WiFi 信号强度 (RSSI, dBm 负值)：仅已连接 WiFi 时存在（新增可选字段，契约"只增不改"）
      if (WiFi.status() == WL_CONNECTED)
      {
        doc["rssi"] = WiFi.RSSI();
      }
      String jsonString;
      serializeJson(doc, jsonString);
      req->send(200, "application/json", jsonString);
    }

    // ===== POST /api/switch —— 单路开关写（JSON 或 form） =====
    // JSON body 累积：框架仅对非 form body（如 application/json）触发 per-route
    // onBody；form body 由框架自动解析为 params（handler 内 getParam 取用）。
    // 单飞槽：两个 JSON POST 分块交错到达时，后到者首块抢占累积槽，先到者的
    // 后续块被丢弃、其 handler 检测到槽位被抢后返回 400（见下方 s_jsonOwner 检查），
    // 防止串扰；空 body 请求因未触发 onBody 同样返回 400，不会解析共享缓冲中的
    // 残留内容（原实现会重放上一次请求的命令，审查 H3）。
    #define API_JSON_BODY_MAX 256
    static AsyncWebServerRequest *s_jsonOwner = nullptr;
    static char s_jsonBody[API_JSON_BODY_MAX];
    static size_t s_jsonBodyLen = 0;

    static void apiSwitchOnBody(AsyncWebServerRequest *req, uint8_t *data, size_t len,
                                size_t index, size_t total)
    {
      (void)total;
      if (index == 0)
      {
        s_jsonOwner = req;  // 首块：（重新）认领本请求为累积目标
        s_jsonBodyLen = 0;
      }
      else if (s_jsonOwner != req)
      {
        return;  // 交错请求：丢弃（onRequest 对空 body 返回 400）
      }
      if (s_jsonBodyLen + len >= sizeof(s_jsonBody))
      {
        return;  // 溢出：丢弃（onRequest 对不完整 body 返回 400）
      }
      memcpy(s_jsonBody + s_jsonBodyLen, data, len);
      s_jsonBodyLen += len;
      s_jsonBody[s_jsonBodyLen] = '\0';
    }

    static void apiHandleSwitch(AsyncWebServerRequest *req)
    {
      apiLogRequest(req);
      if (!apiPathIs(req, "/api/switch"))
      {
        return apiSendError(req, 404, "not_found", "no such API", "path");
      }

      // 1) 限流前置（设备保护：所有写请求都计数）
      if (!apiRateLimitOk(req, true))
      {
        return apiSendError(req, 429, "rate_limited",
                            "write rate limit exceeded (5/s); retry after 1s", nullptr);
      }

      // 2) 参数解析（仅 body 参数有效，query string 参数按契约边车条款视为缺失）
      const char *type = nullptr;
      char typeBuf[16] = {0};   // 必须在 handler 作用域：type 指针会一直用到 findSwitchBinding(),
                                // 若在下面的 if 块内声明，块结束即悬垂（真机曾表现为 type 恒空串）
      bool state = false;
      bool haveType = false;
      bool haveState = false;
      bool isJson = req->header("Content-Type").startsWith("application/json");
      if (isJson)
      {
        // 空 body（onBody 未触发，s_jsonOwner 不是本请求）或累积槽被交错请求抢占：
        // 拒绝解析共享缓冲——否则会重放上一次请求的残留命令（审查 H3）
        if (s_jsonOwner != req || s_jsonBodyLen == 0)
        {
          if (s_jsonOwner == req) { s_jsonOwner = nullptr; s_jsonBodyLen = 0; }
          return apiSendError(req, 400, "missing_param",
                              "missing or truncated JSON body (expected {\"type\":\"<key>\",\"state\":<bool>})", nullptr);
        }
        JsonDocument doc;
        DeserializationError e = deserializeJson(doc, s_jsonBody);
        s_jsonOwner = nullptr;  // 无论成败释放累积槽
        s_jsonBodyLen = 0;
        if (e)
        {
          return apiSendError(req, 400, "missing_param",
                              "malformed JSON body (expected {\"type\":\"<key>\",\"state\":<bool>})", nullptr);
        }
        if (!doc["type"].isNull())
        {
          String typeStr = doc["type"].as<String>();
          strncpy(typeBuf, typeStr.c_str(), sizeof(typeBuf) - 1);
          typeBuf[sizeof(typeBuf) - 1] = '\0';
          type = typeBuf;
          haveType = true;
        }
        if (!doc["state"].isNull())
        {
          haveState = true;
          state = apiParseStateJson(doc["state"]);  // 类型安全：仅 true/"1" 开，其余按关（审查 H2）
        }
      }
      else
      {
        const AsyncWebParameter *p = req->getParam("type", true, false);
        if (p) { type = p->value().c_str(); haveType = true; }
        p = req->getParam("state", true, false);
        if (p)
        {
          haveState = true;
          // 契约：true/"1" → 开；false/"0"/其余 → 关（安全方向）
          state = (p->value() == "1" || p->value() == "true");
        }
      }

      // 3) 参数 + 白名单校验（REST 契约严于 WS：未知 type 报 400 而非静默忽略）
      if (!haveType)
      {
        return apiSendError(req, 400, "missing_param", "missing param: type", "type");
      }
      if (!haveState)
      {
        return apiSendError(req, 400, "missing_param", "missing param: state", "state");
      }
      const SwitchBinding *binding = findSwitchBinding(type);
      if (!binding)
      {
        String t = String(type).substring(0, 16);  // 截断过长 type，防错误消息溢出缓冲
        return apiSendError(req, 400, "invalid_type",
                            ("unknown switch type '" + t +
                             "'; valid: typeC32,typeC1,usbA,fan,fanTemp,chargeLed").c_str(),
                            "type");
      }

      // 4) 入队（主循环任务执行 GPIO/LVGL/NVS/WS 副作用）+ 200 响应体为请求后的开关状态
      Serial.printf("[REST] 写开关: %s = %s\n", type, state ? "on" : "off");
      if (!apiEnqueueCommand(type, state))
      {
        return apiSendError(req, 429, "rate_limited",
                            "command queue full; retry after 1s", nullptr);
      }
      static JsonDocument docResp;
      docResp.clear();
      buildSwitchesJson(docResp["switches"].to<JsonObject>());
      docResp["switches"][binding->key] = state;  // 200 体反映请求值（命令已入队，主循环随后执行并广播）
      String jsonString;
      serializeJson(docResp, jsonString);
      req->send(200, "application/json", jsonString);
    }

    // ===== POST /api/reboot —— 重启（响应须完整到达后才重启） =====
    static void apiHandleReboot(AsyncWebServerRequest *req)
    {
      apiLogRequest(req);
      if (!apiPathIs(req, "/api/reboot"))
      {
        return apiSendError(req, 404, "not_found", "no such API", "path");
      }
      if (!apiRateLimitOk(req, true))
      {
        return apiSendError(req, 429, "rate_limited",
                            "write rate limit exceeded (5/s); retry after 1s", nullptr);
      }
      if (!apiEnqueueCommand("reboot", false))
      {
        return apiSendError(req, 429, "rate_limited",
                            "command queue full; retry after 1s", nullptr);
      }
      // 消费在主循环于响应发出后进行，300ms flush 延迟保证本 200 完整到达
      static const char resp[] = "{\"ok\":true,\"rebooting\":true}";
      req->send(200, "application/json", (const uint8_t *)resp, sizeof(resp) - 1);
    }

    // ===== POST /api/reset —— 出厂重置（破坏性：擦全部 NVS，自动进配网） =====
    static void apiHandleReset(AsyncWebServerRequest *req)
    {
      apiLogRequest(req);
      if (!apiPathIs(req, "/api/reset"))
      {
        return apiSendError(req, 404, "not_found", "no such API", "path");
      }
      if (!apiRateLimitOk(req, true))
      {
        return apiSendError(req, 429, "rate_limited",
                            "write rate limit exceeded (5/s); retry after 1s", nullptr);
      }
      if (!apiEnqueueCommand("reset", false))
      {
        return apiSendError(req, 429, "rate_limited",
                            "command queue full; retry after 1s", nullptr);
      }
      // 生命周期：响应到达 → 主循环落盘 pending 标志 → 重启 → 启动擦除 NVS → 自动配网门户
      static const char resp[] = "{\"ok\":true,\"resetting\":true}";
      req->send(200, "application/json", (const uint8_t *)resp, sizeof(resp) - 1);
    }

    // ===== GET /api —— 路由索引（5 端点 + 方法 + 一句话描述） =====
    static void apiHandleIndex(AsyncWebServerRequest *req)
    {
      apiLogRequest(req);
      if (!apiPathIs(req, "/api"))
      {
        return apiSendError(req, 404, "not_found", "no such API", "path");
      }
      if (!apiRateLimitOk(req, false))
      {
        return apiSendError(req, 429, "rate_limited",
                            "read rate limit exceeded (10/s); retry after 1s", nullptr);
      }
      static JsonDocument doc;
      doc.clear();
      doc["api"] = API_CONTRACT_VERSION;
      doc["docs"] = API_DOC_URL;
      JsonArray eps = doc["endpoints"].to<JsonArray>();
      struct Ep { const char *method; const char *path; const char *desc; };
      const Ep kEps[5] = {
        {"GET",  "/api/status", "开关状态 + 功率/温度（超集字段）"},
        {"GET",  "/api/info",   "设备身份（型号/固件版本/端口名）"},
        {"POST", "/api/switch", "6 路开关写（type+state，JSON 或 form）"},
        {"POST", "/api/reboot", "重启设备（约 2s，开关状态 NVS 持久化）"},
        {"POST", "/api/reset",  "恢复出厂（擦全部 NVS，自动进配网）"},
      };
      for (int i = 0; i < 5; i++)
      {
        JsonObject e = eps.add<JsonObject>();
        e["method"] = kEps[i].method;
        e["path"] = kEps[i].path;
        e["desc"] = kEps[i].desc;
      }
      String jsonString;
      serializeJson(doc, jsonString);
      req->send(200, "application/json", jsonString);
    }

    // ===== WebSocket处理函数 =====
    // 处理WebSocket消息
    void handleWebSocketMessage(void *arg, uint8_t *data, size_t len) {
      AwsFrameInfo *info = (AwsFrameInfo*)arg;
      // len>0：空文本帧不再写 data[len]=0（库对 datalen==0 不恢复该字节，可能破坏
      // 同缓冲下一帧首字节）；空帧直接忽略
      if (info->final && info->index == 0 && info->len == len && len > 0 && info->opcode == WS_TEXT) {
        // 确保数据以null结尾
        data[len] = 0;
        
        // 解析JSON数据
        JsonDocument doc;
        DeserializationError error = deserializeJson(doc, (char*)data);
        
        if (!error) {
          // 使用新的推荐语法检查是否存在action字段
          if (!doc["action"].isNull() && doc["action"] == "switch") {
            String switchType = doc["type"].as<String>();
            bool switchState = apiParseStateJson(doc["state"]);  // 类型安全（审查 H2）

            // 入队，主循环执行并广播（原实现在 tcpip 任务直接调 LVGL/NVS setter，
            // 与主循环渲染/NVS 写入并发，即 TODOS.md T-002；未知类型由 drain 静默忽略）
            if (!apiEnqueueCommand(switchType.c_str(), switchState))
            {
              Serial.println(F("[WS] switch 队列满，本条命令丢弃"));
            }
          }
          // 处理天气/时间配置更新：序列化进 arg，交主循环队列执行（见 webServerDrainCommands）。
          // 原实现在 tcpip 任务直接改全局 String/NVS/NTPClient/Weather，与主循环及
          // NetWorker 的 NTP/天气阻塞调用并发（T-002 竞态窗口）
          else if (!doc["action"].isNull() && doc["action"] == "config") {
            JsonDocument out;
            if (!doc["cityCode"].isNull())        out["c"] = doc["cityCode"].as<String>();
            if (!doc["qWeatherKey"].isNull())     out["k"] = doc["qWeatherKey"].as<String>();
            if (!doc["qWeatherApiHost"].isNull()) out["h"] = doc["qWeatherApiHost"].as<String>();
            if (!doc["timeZone"].isNull())        out["t"] = doc["timeZone"].as<uint8_t>();
            if (!doc["ntpServer"].isNull())       out["n"] = doc["ntpServer"].as<String>();
            if (!doc["syncTime"].isNull())        out["s"] = doc["syncTime"].as<float>();
            char argbuf[176];
            size_t n = serializeJson(out, argbuf, sizeof(argbuf));
            if (n == 0)
            {
              Serial.println(F("[WS] config 序列化超长，本条忽略"));
            }
            else if (!apiEnqueueCommand("config", false, argbuf))
            {
              Serial.println(F("[WS] config 队列满，本条忽略"));
            }
          }
        }
      }
    }
    
    // WebSocket事件处理
    void onEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type,
                 void *arg, uint8_t *data, size_t len) {
      switch (type) {
        case WS_EVT_CONNECT:
          Serial.printf("WebSocket客户端 #%u 已连接\n", client->id());
          // 高频传感器广播(100ms)下，客户端稍慢就会把发送队列塞满。
          // 默认行为(队列满即断开)会导致周期掉线重连，而重连会重新下发配置，
          // 覆盖用户正在编辑的配置输入框 —— 改为丢弃旧消息而不是断开连接。
          client->setCloseClientOnQueueFull(false);
          // 客户端连接后立即发送当前开关状态与配置给该客户端
          sendSwitchStates(client);
          sendConfig(client);
          break;
        case WS_EVT_DISCONNECT:
          Serial.printf("WebSocket客户端 #%u 已断开连接\n", client->id());
          break;
        case WS_EVT_DATA:
          handleWebSocketMessage(arg, data, len);
          break;
        case WS_EVT_PONG:
        case WS_EVT_ERROR:
          break;
      }
    }

    // 初始化WebSocket
void setupWebSocket() {
    ws.onEvent(onEvent);
    server.addHandler(&ws);
  }

  // 初始化Web服务器
void setupWebServer() {
    // REST 命令队列（LwIP 任务入队 → 主循环 web_server_run 消费）
    if (!s_cmdQueue)
    {
        s_cmdQueue = xQueueCreate(8, sizeof(WebCommand));
    }

    // 路由处理
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request) {
      // 用 (uint8_t*, len) 重载 → AsyncProgmemResponse：直接从 PROGMEM 流式读取页面，
      // 避免把 ~49KB 页面整体拷贝进堆内存 String（AsyncBasicResponse 路径），
      // 减轻堆压力（WebSocket 高频广播已占用大量堆），降低页面打开时内存耗尽重启的风险。
      request->send(200, "text/html; charset=UTF-8", (const uint8_t *)index_html, strlen_P(index_html));
    });

    // ===== REST /api/*（契约: docs/api.md v1.0） =====
    // 注意注册顺序：框架 canHandle 做前缀匹配，/api 索引路由必须最后注册
    server.on("/api/status", HTTP_GET, apiHandleStatus);
    server.on("/api/info", HTTP_GET, apiHandleInfo);
    // JSON body 走 onBody 累积；form body 参数由框架自动解析（见 apiHandleSwitch）
    server.on("/api/switch", HTTP_POST, apiHandleSwitch, nullptr, apiSwitchOnBody);
    server.on("/api/reboot", HTTP_POST, apiHandleReboot);
    server.on("/api/reset", HTTP_POST, apiHandleReset);
    server.on("/api", HTTP_GET, apiHandleIndex);

    // 未知 /api/* → JSON 404 信封（其他路径保持框架默认行为）
    server.onNotFound([](AsyncWebServerRequest *req) {
      if (req->url().startsWith("/api"))
      {
        apiSendError(req, 404, "not_found",
                     ("no such API: " + req->url().substring(0, 40)).c_str(), "path");
      }
      else
      {
        req->send(404);
      }
    });

    server.begin();
  }

  // 配网期间停止 Web 服务器，释放端口 80 给 WiFiManager 配置门户
  void web_server_stop() {
    server.end();
  }

  // 配网结束后重启 Web 服务器
  void web_server_start() {
    server.begin();
  }
  
  // ===== 数据发送函数 =====
  // 修改sendSensorData函数添加新数据
  
  void sendSensorData() {
    if (ws.count() > 0) {
      // 创建JSON格式的数据
      JsonDocument doc;
      
      // 添加时间戳
      char timeStr[6];
      unsigned long currentTime = millis();
      sprintf(timeStr, "%02d:%02d", (currentTime / 60000) % 60, (currentTime / 1000) % 60);
      doc["time"] = String(timeStr);
      
      // 添加主电源输入数据
      JsonObject mainPowerData = doc["mainPower"].to<JsonObject>();
      mainPowerData["voltage"] = ina219_get_voltage();
      mainPowerData["current"] = ina219_get_current();
      mainPowerData["power"] = ina219_get_power();
      
      // 为每个Type-C接口图表组生成数据
      for (int i = 1; i <= 3; i++) {
        // 反转group编号：1->3, 2->2, 3->1
        int group = 4 - i;
        String groupKey = "group" + String(i);
        JsonObject groupData = doc[groupKey].to<JsonObject>();
        groupData["voltage"] = ina3221_get_voltage(group);
        groupData["current"] = ina3221_get_current(group);
        groupData["power"] = ina3221_get_power(group);
      }
      
      // 添加USB-A OUT4数据
      JsonObject usbA4Data = doc["usbA4"].to<JsonObject>();
      usbA4Data["voltage"] = adc_get_voltage0();
      
      // 添加USB-A OUT5数据
      JsonObject usbA5Data = doc["usbA5"].to<JsonObject>();
      usbA5Data["voltage"] = adc_get_voltage1();
      
      // 添加系统温度数据
      doc["systemTemp"] = adc_get_temperature();
      // WiFi 信号强度 (RSSI, dBm 负值)：仅已连接 WiFi 时携带（与 /api/status 同构）
      if (WiFi.status() == WL_CONNECTED)
      {
        doc["rssi"] = WiFi.RSSI();
      }
  
      // 序列化并发送JSON数据
      String jsonString;
      serializeJson(doc, jsonString);
      ws.textAll(jsonString);
    }
  }

  void web_server_run() {
    webServerDrainCommands();  // REST 命令队列（本函数运行于 Arduino 主循环任务 → LVGL/NVS 安全）
    ws.cleanupClients(); // 清理已断开的客户端
  
    // 定时发送新的随机数据
    unsigned long currentTime = millis();
    if (currentTime - lastTime >= interval) {
      lastTime = currentTime;
      sendSensorData();  // 发送传感器数据
    }
  }
