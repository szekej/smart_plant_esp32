let pumpTimeout = null;
let historyData = [];

// ==========================================
// 1. Nawigacja między zakładkami
// ==========================================

function initializeTabs() {
    const buttons = document.querySelectorAll('[data-tab-target]');
    const panels = document.querySelectorAll('.tab-panel');

    buttons.forEach(button => {
        button.addEventListener('click', () => {
            const target = button.dataset.tabTarget;

            buttons.forEach(item => {
                const active = item === button;

                item.classList.toggle('active', active);
                item.setAttribute(
                    'aria-selected',
                    active ? 'true' : 'false'
                );
            });

            panels.forEach(panel => {
                panel.hidden = panel.id !== `tab-${target}`;
            });

            // Canvas musi zostać przerysowany, gdy panel jest już widoczny.
            if (target === 'history') {
                requestAnimationFrame(() => {
                    requestAnimationFrame(drawChart);
                });
            }
        });
    });
}


// ==========================================
// 2. Synchronizacja czasu ESP32
// ==========================================

async function syncTime() {
    try {
        const timestamp = Math.floor(Date.now() / 1000);

        const response = await fetch('/api/time/sync', {
            method: 'POST',
            headers: {
                'Content-Type': 'application/x-www-form-urlencoded'
            },
            body: 'timestamp=' + timestamp
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        console.log(
            'Czas ESP32 zsynchronizowany:',
            new Date(timestamp * 1000).toLocaleString()
        );
    } catch (error) {
        console.error(
            'Nie udało się zsynchronizować czasu ESP32:',
            error
        );
    }
}


// ==========================================
// 3. Pobieranie historii wilgotności
// ==========================================

async function updateHistory() {
    try {
        const response = await fetch('/api/history', {
            cache: 'no-store'
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        const data = await response.json();

        historyData = Array.isArray(data.history)
            ? data.history.filter(item =>
                Number.isFinite(item.time) &&
                Number.isFinite(item.moisture)
            )
            : [];

        document.getElementById('historyStatus').textContent =
            'Zapisano pomiarów: ' + historyData.length + '/60';

        drawChart();

    } catch (error) {
        document.getElementById('historyStatus').textContent =
            'Nie udało się pobrać historii';
    }
}


// ==========================================
// 3.1. Czyszczenie historii pomiarów
// ==========================================

async function clearHistory() {
    const confirmed = window.confirm(
        'Czy na pewno chcesz usunąć wszystkie zapisane pomiary wilgotności?\n\n' +
        'Tej operacji nie można cofnąć.'
    );

    if (!confirmed) {
        return;
    }

    const status = document.getElementById('historyStatus');

    try {
        status.textContent = 'Usuwanie historii...';

        const response = await fetch('/api/history/clear', {
            method: 'POST'
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        const result = await response.json();

        if (result.status !== 'cleared') {
            throw new Error('Nieprawidłowa odpowiedź serwera');
        }

        historyData = [];

        drawChart();

        status.textContent = 'Zapisano pomiarów: 0/60';

        console.log('Historia pomiarów została wyczyszczona');

    } catch (error) {
        console.error('Błąd czyszczenia historii:', error);

        status.textContent =
            'Nie udało się wyczyścić historii';
    }
}


// ==========================================
// 4. Rysowanie wykresu Canvas
// ==========================================

function formatChartTime(timestamp) {
    const date = new Date(timestamp * 1000);

    return date.toLocaleString('pl-PL', {
        day: '2-digit',
        month: '2-digit',
        hour: '2-digit',
        minute: '2-digit'
    });
}

function drawChart() {
    const canvas = document.getElementById('historyChart');

    if (!canvas) {
        return;
    }

    const width = canvas.clientWidth;
    const height = canvas.clientHeight;

    // Ukryty panel ma wymiary 0x0. Wykres narysujemy po jego otwarciu.
    if (width <= 0 || height <= 0) {
        return;
    }

    const startThreshold = Number(
        document.getElementById('startThreshold').value
    );

    const stopThreshold = Number(
        document.getElementById('stopThreshold').value
    );

    const ctx = canvas.getContext('2d');
    const pixelRatio = window.devicePixelRatio || 1;

    canvas.width = Math.round(width * pixelRatio);
    canvas.height = Math.round(height * pixelRatio);

    ctx.scale(pixelRatio, pixelRatio);

    // Marginesy wykresu
    const left = 38;
    const right = 12;
    const top = 12;
    const bottom = 28;

    const chartWidth = width - left - right;
    const chartHeight = height - top - bottom;

    ctx.clearRect(0, 0, width, height);

    // Linie siatki i opisy osi Y
    ctx.font = '11px Arial';
    ctx.textAlign = 'right';
    ctx.textBaseline = 'middle';

    for (let value = 0; value <= 100; value += 25) {
        const y = top + chartHeight -
            (value / 100) * chartHeight;

        ctx.beginPath();
        ctx.strokeStyle = '#e8eee9';
        ctx.lineWidth = 1;

        ctx.moveTo(left, y);
        ctx.lineTo(width - right, y);
        ctx.stroke();

        ctx.fillStyle = '#718078';
        ctx.fillText(value + '%', left - 8, y);
    }

    // Progi automatycznego podlewania
    const thresholds = [
        {
            value: startThreshold,
            color: '#d97706',
            label: 'Próg podlewania'
        },
        {
            value: stopThreshold,
            color: '#2563eb',
            label: 'Próg zakończenia'
        }
    ];

    thresholds.forEach(threshold => {
        if (
            !Number.isFinite(threshold.value) ||
            threshold.value < 0 ||
            threshold.value > 100
        ) {
            return;
        }

        const y = top + chartHeight -
            (threshold.value / 100) * chartHeight;

        ctx.beginPath();
        ctx.setLineDash([6, 4]);
        ctx.strokeStyle = threshold.color;
        ctx.lineWidth = 1.5;

        ctx.moveTo(left, y);
        ctx.lineTo(width - right, y);
        ctx.stroke();

        ctx.setLineDash([]);

        ctx.fillStyle = threshold.color;
        ctx.font = '10px Arial';
        ctx.textAlign = 'left';
        ctx.textBaseline = 'bottom';

        ctx.fillText(
            threshold.label + ' (' + threshold.value + '%)',
            left + 5,
            y - 3
        );
    });

    // Brak danych
    if (historyData.length === 0) {
        ctx.fillStyle = '#718078';
        ctx.textAlign = 'center';
        ctx.fillText(
            'Oczekiwanie na pomiary...',
            width / 2,
            height / 2
        );
        return;
    }

    // Pozycje punktów na podstawie rzeczywistego czasu
    const firstTime = historyData[0].time;
    const lastTime = historyData[historyData.length - 1].time;
    const timeRange = lastTime - firstTime;

    const points = historyData.map(item => {
        const x = timeRange === 0
            ? left + chartWidth / 2
            : left + ((item.time - firstTime) / timeRange) * chartWidth;

        const moisture = Math.max(
            0,
            Math.min(100, item.moisture)
        );

        const y = top + chartHeight -
            (moisture / 100) * chartHeight;

        return { x, y, moisture, time: item.time };
    });

    // Linia wykresu
    if (points.length > 1) {
        ctx.beginPath();
        ctx.strokeStyle = '#26834a';
        ctx.lineWidth = 2.5;
        ctx.lineJoin = 'round';
        ctx.lineCap = 'round';

        points.forEach((point, index) => {
            if (index === 0) {
                ctx.moveTo(point.x, point.y);
            } else {
                ctx.lineTo(point.x, point.y);
            }
        });

        ctx.stroke();
    }

    // Punkty pomiarowe
    points.forEach((point, index) => {
        const isLatest = index === points.length - 1;

        ctx.beginPath();
        ctx.arc(
            point.x,
            point.y,
            isLatest ? 5 : 3,
            0,
            Math.PI * 2
        );

        ctx.fillStyle = isLatest ? '#14532d' : '#26834a';
        ctx.fill();

        if (isLatest) {
            ctx.beginPath();
            ctx.arc(point.x, point.y, 7, 0, Math.PI * 2);
            ctx.strokeStyle = '#14532d';
            ctx.lineWidth = 1.5;
            ctx.stroke();
        }
    });

    // Opisy osi X
    ctx.fillStyle = '#718078';
    ctx.font = '10px Arial';
    ctx.textBaseline = 'top';

    const labelCount = Math.min(4, points.length);

    for (let i = 0; i < labelCount; i++) {
        const index = labelCount === 1
            ? 0
            : Math.round(
                (i / (labelCount - 1)) * (points.length - 1)
            );

        const point = points[index];

        ctx.textAlign = i === 0
            ? 'left'
            : i === labelCount - 1
                ? 'right'
                : 'center';

        ctx.fillText(
            formatChartTime(point.time),
            point.x,
            height - bottom + 10
        );
    }
}


// ==========================================
// 5. Sterowanie pompą
// ==========================================

async function startPump() {
    try {
        const response = await fetch('/api/pump/start', {
            method: 'POST'
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        document.getElementById('pumpState').textContent = 'ON';

        document.getElementById('pumpStatus').textContent =
            'Pompa uruchomiona';

        clearTimeout(pumpTimeout);

        pumpTimeout = setTimeout(() => {
            document.getElementById('pumpState').textContent = 'OFF';

            document.getElementById('pumpStatus').textContent =
                'Pompa nieaktywna';
        }, 3000);

    } catch (error) {
        document.getElementById('pumpStatus').textContent =
            'Nie udało się uruchomić pompy';
    }
}

async function stopPump() {
    try {
        const response = await fetch('/api/pump/stop', {
            method: 'POST'
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        clearTimeout(pumpTimeout);

        document.getElementById('pumpState').textContent = 'OFF';

        document.getElementById('pumpStatus').textContent =
            'Pompa zatrzymana';

    } catch (error) {
        document.getElementById('pumpStatus').textContent =
            'Nie udało się zatrzymać pompy';
    }
}


// ==========================================
// 6. Konfiguracja automatycznego podlewania
// ==========================================

async function loadWateringConfig() {
    const status = document.getElementById('wateringStatus');

    try {
        const response = await fetch('/api/watering/config', {
            cache: 'no-store'
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        const config = await response.json();

        document.getElementById('wateringEnabled').checked =
            config.enabled;

        document.getElementById('startThreshold').value =
            config.start_threshold;

        document.getElementById('stopThreshold').value =
            config.stop_threshold;

        document.getElementById('wateringMode').textContent =
            config.dry_run
                ? 'Tryb: DRY RUN – pompa nie będzie uruchamiana automatycznie'
                : 'Tryb: NORMAL';

        status.textContent = 'Konfiguracja załadowana';

        // Aktualizacja wykresu, jeśli użytkownik jest na zakładce Historia.
        drawChart();

    } catch (error) {
        status.textContent = 'Nie udało się pobrać konfiguracji';
    }
}

async function saveWateringConfig() {
    const status = document.getElementById('wateringStatus');

    const enabled =
        document.getElementById('wateringEnabled').checked;

    const startThreshold = Number(
        document.getElementById('startThreshold').value
    );

    const stopThreshold = Number(
        document.getElementById('stopThreshold').value
    );

    if (
        !Number.isInteger(startThreshold) ||
        !Number.isInteger(stopThreshold) ||
        startThreshold < 0 ||
        stopThreshold > 100 ||
        startThreshold >= stopThreshold
    ) {
        status.textContent =
            'Błędne progi. Wymagane: start < zakończenie (0–100%).';

        return;
    }

    const params = new URLSearchParams();

    params.append('enabled', enabled ? '1' : '0');
    params.append('start_threshold', startThreshold);
    params.append('stop_threshold', stopThreshold);

    try {
        const response = await fetch('/api/watering/config', {
            method: 'POST',
            headers: {
                'Content-Type': 'application/x-www-form-urlencoded'
            },
            body: params.toString()
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        const config = await response.json();

        document.getElementById('wateringMode').textContent =
            config.dry_run
                ? 'Tryb: DRY RUN – pompa nie będzie uruchamiana automatycznie'
                : 'Tryb: NORMAL';

        if (!config.enabled) {
            status.textContent =
                'Automatyka wyłączona – konfiguracja zapisana';
        } else if (config.dry_run) {
            status.textContent =
                'Automatyka włączona – DRY RUN, pompa nie uruchomi się automatycznie';
        } else {
            status.textContent =
                'Automatyka podlewania włączona – tryb normalny';
        }

        drawChart();

    } catch (error) {
        status.textContent = 'Nie udało się zapisać konfiguracji';
    }
}

async function updateWateringStatus() {
    try {
        const response = await fetch('/api/watering/status', {
            cache: 'no-store'
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        const data = await response.json();

        const stateElement =
            document.getElementById('wateringRuntimeState');

        const remainingElement =
            document.getElementById('wateringRemaining');

        const states = {
            IDLE: 'Oczekiwanie na podlewanie',
            WATERING: 'Podlewanie',
            SOAKING: 'Przerwa na wchłonięcie wody',
            COOLDOWN: 'Czas oczekiwania przed kolejnym cyklem',
            UNKNOWN: 'Nieznany stan'
        };

        stateElement.textContent =
            states[data.state] || states.UNKNOWN;

        if (!data.enabled) {
            stateElement.textContent = 'Automatyka wyłączona';
        }

        if (data.remaining_seconds > 0) {
            remainingElement.textContent =
                'Pozostały czas: ' + data.remaining_seconds + ' s';
        } else {
            remainingElement.textContent = '';
        }

        if (data.dry_run && data.enabled) {
            remainingElement.textContent +=
                ' · DRY RUN – pompa nie zostanie uruchomiona';
        }

    } catch (error) {
        console.error('Błąd pobierania statusu podlewania:', error);
    }
}


// ==========================================
// 7. Aktualizacja wilgotności
// ==========================================

async function updateMoisture() {
    try {
        const response = await fetch('/api/moisture', {
            cache: 'no-store'
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        const data = await response.json();
        const moisture = data.moisture;

        const moistureElement = document.getElementById('moisture');
        const statusElement = document.getElementById('status');

        const startThreshold =
            Number(document.getElementById('startThreshold').value);

        const stopThreshold =
            Number(document.getElementById('stopThreshold').value);

        moistureElement.textContent = moisture + '%';

        moistureElement.classList.remove(
            'moisture-dry',
            'moisture-optimal',
            'moisture-wet'
        );

        let condition;

        if (moisture < startThreshold) {
            condition = 'Gleba sucha';
            moistureElement.classList.add('moisture-dry');
        } else if (moisture >= stopThreshold) {
            condition = 'Gleba mokra';
            moistureElement.classList.add('moisture-wet');
        } else {
            condition = 'Optymalna wilgotność';
            moistureElement.classList.add('moisture-optimal');
        }

        statusElement.textContent =
            condition + ' · Ostatni odczyt: ' +
            new Date().toLocaleTimeString();

    } catch (error) {
        console.error('Błąd pobierania wilgotności:', error);

        document.getElementById('status').textContent =
            'Błąd pobierania danych';
    }
}


// ==========================================
// 8. Konfiguracja Wi-Fi
// ==========================================

async function saveWifiConfig() {
    const status = document.getElementById('wifiStatus');

    const config = {
        router_ssid: document.getElementById('routerSsid').value.trim(),
        router_password: document.getElementById('routerPassword').value,
        hotspot_ssid: document.getElementById('hotspotSsid').value.trim(),
        hotspot_password: document.getElementById('hotspotPassword').value
    };

    const networks = [
        {
            name: 'Router',
            ssid: config.router_ssid,
            password: config.router_password
        },
        {
            name: 'Hotspot',
            ssid: config.hotspot_ssid,
            password: config.hotspot_password
        }
    ];

    for (const network of networks) {
        if (network.ssid.length > 32 || network.password.length > 63) {
            status.textContent =
                network.name + ': przekroczono maksymalną długość danych.';
            return;
        }

        if (
            (network.ssid.length === 0) !==
            (network.password.length === 0)
        ) {
            status.textContent =
                network.name + ': podaj zarówno SSID, jak i hasło.';
            return;
        }

        if (
            network.ssid.length > 0 &&
            network.password.length < 8
        ) {
            status.textContent =
                network.name + ': hasło musi mieć co najmniej 8 znaków.';
            return;
        }
    }

    if (!config.router_ssid && !config.hotspot_ssid) {
        status.textContent =
            'Skonfiguruj przynajmniej jedną sieć Wi-Fi.';
        return;
    }

    try {
        status.textContent = 'Zapisywanie konfiguracji...';

        const response = await fetch('/api/wifi/config', {
            method: 'POST',
            headers: {
                'Content-Type': 'application/json'
            },
            body: JSON.stringify(config)
        });

        if (!response.ok) {
            throw new Error('HTTP ' + response.status);
        }

        const result = await response.json();

        if (result.status !== 'saved') {
            throw new Error('Nieprawidłowa odpowiedź serwera');
        }

        document.getElementById('routerPassword').value = '';
        document.getElementById('hotspotPassword').value = '';

        status.textContent =
            'Konfiguracja zapisana. Zrestartuj ESP32, aby zastosować zmiany.';

    } catch (error) {
        console.error('Błąd zapisywania konfiguracji Wi-Fi:', error);

        status.textContent =
            'Nie udało się zapisać konfiguracji Wi-Fi.';
    }
}


// ==========================================
// 9. Uruchomienie aplikacji
// ==========================================

document.addEventListener('DOMContentLoaded', () => {
    // Inicjalizacja nawigacji
    initializeTabs();

    // Pierwsze pobranie danych
    syncTime();
    updateMoisture();
    updateHistory();
    loadWateringConfig();
    updateWateringStatus();

    // Odświeżanie działa niezależnie od aktywnej zakładki.
    setInterval(updateMoisture, 2000);
    setInterval(updateHistory, 10000);
    setInterval(updateWateringStatus, 2000);

    // Ponowna synchronizacja czasu co godzinę.
    setInterval(syncTime, 3600000);

    // Przerysowanie wykresu po zmianie rozmiaru okna.
    window.addEventListener('resize', drawChart);
});