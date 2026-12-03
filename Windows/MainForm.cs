using System.IO.Compression;
using System.Runtime.InteropServices;
using NAudio.CoreAudioApi;
using NAudio.Wave;

namespace SaringMic;

internal sealed class MainForm : Form
{
    private sealed record Endpoint(string Id, string Name);

    private readonly ComboBox microphones = new() { DropDownStyle = ComboBoxStyle.DropDownList, Dock = DockStyle.Fill };
    private readonly ComboBox tones = new() { DropDownStyle = ComboBoxStyle.DropDownList, Dock = DockStyle.Fill };
    private readonly TrackBar suppression = new() { Maximum = 100, Value = 100 };
    private readonly TrackBar echo = new() { Maximum = 100 };
    private readonly TrackBar reverb = new() { Maximum = 100 };
    private readonly CheckBox includeSystemAudio = new() { Text = "Sertakan audio sistem", AutoSize = true };
    private readonly TrackBar systemAudioVolume = new() { Maximum = 100, Value = 70, Enabled = false };
    private readonly Button refresh = new() { Text = "Segarkan", AutoSize = true };
    private readonly Button live = new() { Text = "Mulai", AutoSize = true };
    private readonly Button record = new() { Text = "Mulai Rekam", AutoSize = true };
    private readonly Button original = new() { Text = "Putar Asli", AutoSize = true };
    private readonly Button processed = new() { Text = "Putar dengan Efek", AutoSize = true };
    private readonly Button withoutTone = new() { Text = "Putar Tanpa Studio", AutoSize = true };
    private readonly Label status = new() { AutoSize = true, Dock = DockStyle.Fill };
    private readonly LinkLabel install = new() { Text = "Panduan VB-CABLE", AutoSize = true };
    private readonly Button installDriver = new() { Text = "Pasang VB-CABLE", AutoSize = true };
    private readonly Label updateLabel = new() { AutoSize = true, Visible = false };
    private readonly Button updateButton = new() { Text = "Perbarui", AutoSize = true, Visible = false };
    private readonly System.Windows.Forms.Timer recordTimer = new() { Interval = 5000 };
    private readonly ToolStripMenuItem trayLive = new("Mulai");
    private readonly ContextMenuStrip trayMenu = new();
    private readonly NotifyIcon tray = new() { Text = "Saring Mic" };

    private Endpoint? cable;
    private AudioSession? session;
    private WasapiRecorder? recorder;
    private WasapiPlayer? player;
    private MMDevice? recordingDevice;
    private MMDevice? playbackDevice;
    private float[]? recording;
    private int samplesRecorded;
    private bool changingPreset;
    private bool installingDriver;
    private AppUpdate? pendingUpdate;
    private bool quitting;

    private Endpoint? Input => microphones.SelectedItem as Endpoint;
    private AudioSettings Settings => new((uint)suppression.Value, (Tone)tones.SelectedIndex, (uint)echo.Value, (uint)reverb.Value);

    internal MainForm()
    {
        Text = "Saring Mic";
        Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath) ?? SystemIcons.Application;
        tray.Icon = Icon;
        AutoScaleMode = AutoScaleMode.Font;
        StartPosition = FormStartPosition.CenterScreen;
        ClientSize = new Size(570, 500);
        MinimumSize = new Size(480, 380);

        var layout = new TableLayoutPanel
        {
            Dock = DockStyle.Fill, AutoScroll = true, ColumnCount = 2, Padding = new Padding(16),
        };
        layout.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100));
        layout.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
        AddRow(layout, new Label { Text = "Mikrofon sumber", AutoSize = true });
        microphones.DisplayMember = nameof(Endpoint.Name);
        AddRow(layout, microphones, refresh);
        AddRow(layout, new Label { Text = "Karakter vokal", AutoSize = true });
        tones.Items.AddRange(["Bersih", "Studio", "Vokal Konser"]);
        tones.SelectedIndex = 0;
        AddRow(layout, tones);
        AddLevel(layout, "Penyaring bising", suppression, ApplySettings);
        AddLevel(layout, "Echo ringan", echo, ApplySettings);
        AddLevel(layout, "Reverb", reverb, ApplySettings);
        AddRow(layout, includeSystemAudio);
        AddLevel(layout, "Volume audio sistem", systemAudioVolume,
            () => session?.SetSystemAudioVolume(systemAudioVolume.Value));
        AddRow(layout, Flow(live, installDriver, install));
        AddRow(layout, new Label
        {
            Text = "Di aplikasi panggilan, pilih CABLE Output sebagai mikrofon.",
            AutoSize = true,
        });
        AddRow(layout, new Label { Text = "Tes Suara", AutoSize = true, Margin = new Padding(3, 18, 3, 0) });
        AddRow(layout, Flow(record, original, processed, withoutTone));
        AddRow(layout, Flow(updateLabel, updateButton));
        AddRow(layout, status);
        Controls.Add(layout);

        refresh.Click += (_, _) => RefreshDevices();
        microphones.SelectedIndexChanged += (_, _) => UpdateControls();
        live.Click += (_, _) => ToggleLive();
        trayLive.Click += (_, _) => ToggleLive();
        includeSystemAudio.CheckedChanged += (_, _) => ApplySystemAudio();
        tones.SelectedIndexChanged += (_, _) =>
        {
            if (Settings.Tone == Tone.Concert)
            {
                changingPreset = true;
                suppression.Value = 0;
                echo.Value = reverb.Value = 100;
                changingPreset = false;
            }
            ApplySettings();
        };

        record.Click += (_, _) => ToggleRecording();
        recordTimer.Tick += (_, _) => FinishRecording();
        original.Click += (_, _) => PlayRecording(null);
        processed.Click += (_, _) => PlayRecording(Settings);
        withoutTone.Click += (_, _) => PlayRecording(Settings with { Tone = Tone.Clean });
        installDriver.Click += async (_, _) => await InstallCableDriver();
        install.LinkClicked += (_, _) =>
        {
            try
            {
                using var browser = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(
                    "https://vb-audio.com/Cable/") { UseShellExecute = true });
            }
            catch (Exception error)
            {
                status.Text = $"Buka https://vb-audio.com/Cable/ untuk mengunduh VB-CABLE. {error.Message}";
            }
        };

        updateButton.Click += async (_, _) => await InstallUpdate();
        trayMenu.Items.Add("Buka Pengaturan", null, (_, _) => ShowSettings());
        trayMenu.Items.Add(trayLive);
        trayMenu.Items.Add("Keluar dari Saring Mic", null, (_, _) =>
        {
            quitting = true;
            Close();
        });
        tray.ContextMenuStrip = trayMenu;
        tray.DoubleClick += (_, _) => ShowSettings();
        tray.Visible = true;
        Shown += async (_, _) =>
        {
            RefreshDevices();
            await CheckUpdate();
        };
    }

    private static void AddRow(TableLayoutPanel layout, Control first, Control? second = null)
    {
        int row = layout.RowCount++;
        layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        layout.Controls.Add(first, 0, row);
        if (second is null)
            layout.SetColumnSpan(first, 2);
        else
            layout.Controls.Add(second, 1, row);
    }

    private static void AddLevel(TableLayoutPanel layout, string title, TrackBar slider, Action apply)
    {
        slider.AccessibleName = title;
        slider.Dock = DockStyle.Fill;
        slider.TickStyle = TickStyle.None;
        slider.AutoSize = false;
        slider.Height = 27;
        slider.LargeChange = 10;
        var label = new Label
        {
            AutoSize = true, Dock = DockStyle.Fill, TextAlign = ContentAlignment.MiddleLeft,
            Text = $"{title} {slider.Value}%",
        };
        slider.ValueChanged += (_, _) =>
        {
            label.Text = $"{title} {slider.Value}%";
            apply();
        };
        AddRow(layout, slider, label);
    }

    private static FlowLayoutPanel Flow(params Control[] controls)
    {
        var row = new FlowLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink };
        row.Controls.AddRange(controls);
        return row;
    }

    private void RefreshDevices()
    {
        try
        {
            using var devices = new MMDeviceEnumerator();
            string? preferred = Input?.Id;
            if (preferred is null && devices.TryGetDefaultAudioEndpoint(DataFlow.Capture, Role.Multimedia, out var defaultMic))
            {
                using (defaultMic)
                    preferred = defaultMic.ID;
            }

            using var inputs = devices.EnumerateAudioEndPoints(DataFlow.Capture, DeviceState.Active);
            using var outputs = devices.EnumerateAudioEndPoints(DataFlow.Render, DeviceState.Active);
            var available = new List<Endpoint>();
            bool cableCaptureActive = false;
            foreach (var input in inputs)
            {
                using (input)
                {
                    if (AudioSession.IsCable(input))
                        cableCaptureActive = true;
                    else
                        available.Add(new Endpoint(input.ID, input.FriendlyName));
                }
            }

            cable = null;
            if (cableCaptureActive)
            {
                foreach (var output in outputs)
                {
                    using (output)
                    {
                        if (!AudioSession.IsCable(output))
                            continue;

                        var endpoint = new Endpoint(output.ID, output.FriendlyName);
                        cable ??= endpoint;
                        if (endpoint.Name.Contains("CABLE Input", StringComparison.OrdinalIgnoreCase))
                        {
                            cable = endpoint;
                            break;
                        }
                    }
                }
            }

            microphones.BeginUpdate();
            microphones.Items.Clear();
            microphones.Items.AddRange(available.ToArray());
            microphones.SelectedIndex = available.Count == 0
                ? -1
                : Math.Max(0, available.FindIndex(endpoint => endpoint.Id == preferred));
            microphones.EndUpdate();
            status.Text = cable is null ? "Aktifkan CABLE Input dan CABLE Output. Tes Suara tetap tersedia."
                : $"Output virtual tersedia ({cable.Name}).";
        }
        catch (Exception error)
        {
            status.Text = $"Gagal membaca perangkat audio. {error.Message}";
        }
        UpdateControls();
    }

    private void ToggleLive()
    {
        if (session is not null)
        {
            StopLive("Mikrofon virtual berhenti.");
            return;
        }

        if (Input is not { } input || cable is not { } output || recorder is not null)
            return;

        StopPlayback();
        try
        {
            var current = new AudioSession();
            session = current;
            current.Start(input.Id, output.Id, Settings, error =>
            {
                if (session == current)
                    StopLive($"Sambungan audio berhenti. {error?.Message}");
            });
            status.Text = "Mikrofon virtual aktif.";
            if (includeSystemAudio.Checked)
                ApplySystemAudio();
        }
        catch (Exception error)
        {
            StopLive($"Gagal memulai audio. {error.Message}");
        }
        UpdateControls();
    }

    private void ApplySystemAudio()
    {
        systemAudioVolume.Enabled = includeSystemAudio.Checked;
        if (session is not { } current)
            return;

        if (!includeSystemAudio.Checked)
        {
            current.StopSystemAudio();
            status.Text = "Mikrofon virtual aktif.";
            return;
        }

        void CaptureFailed(Exception? error)
        {
            if (session != current)
                return;
            includeSystemAudio.Checked = false;
            status.Text = $"Audio sistem berhenti. Mikrofon virtual tetap aktif. {error?.Message}";
        }

        try
        {
            current.StartSystemAudio(systemAudioVolume.Value, CaptureFailed);
            status.Text = "Mikrofon virtual aktif dengan audio sistem.";
        }
        catch (Exception error)
        {
            CaptureFailed(error);
        }
    }

    private void StopLive(string message)
    {
        var current = session;
        session = null;
        current?.Dispose();
        status.Text = message;
        UpdateControls();
    }

    private void ApplySettings()
    {
        if (!changingPreset)
        {
            session?.Apply(Settings);
            UpdateControls();
        }
    }

    private void ToggleRecording()
    {
        if (recorder is not null)
        {
            FinishRecording();
            return;
        }
        if (Input is not { } input || session is not null)
            return;

        StopPlayback();
        try
        {
            using var devices = new MMDeviceEnumerator();
            recordingDevice = devices.GetDevice(input.Id);
            var current = AudioSession.CreateRecorder(recordingDevice);
            recorder = current;
            var samples = new float[AudioPipeline.SampleRate * 5];
            recording = null;
            samplesRecorded = 0;
            current.DataAvailable += (bytes, _, _, _) =>
            {
                var incoming = MemoryMarshal.Cast<byte, float>(bytes);
                int count = Math.Min(incoming.Length, samples.Length - samplesRecorded);
                incoming[..count].CopyTo(samples.AsSpan(samplesRecorded));
                samplesRecorded += count;
            };
            current.RecordingStopped += (_, args) =>
            {
                if (recorder == current)
                    FinishRecording(args.Exception ?? new InvalidOperationException("Sambungan mikrofon berhenti."));
            };
            recording = samples;
            current.StartRecording();
            recordTimer.Start();
            status.Text = "Merekam hingga lima detik…";
        }
        catch (Exception error)
        {
            FinishRecording(error);
        }
        UpdateControls();
    }

    private void FinishRecording(Exception? error = null)
    {
        recordTimer.Stop();
        var current = recorder;
        recorder = null;
        current?.Dispose();
        recordingDevice?.Dispose();
        recordingDevice = null;

        if (error is not null || samplesRecorded == 0)
        {
            recording = null;
            status.Text = error is null ? "Belum ada suara yang direkam." : $"Gagal merekam. {error.Message}";
        }
        else if (recording is not null)
        {
            Array.Resize(ref recording, samplesRecorded);
            status.Text = "Rekaman siap diputar.";
        }
        UpdateControls();
    }

    private void PlayRecording(AudioSettings? settings)
    {
        if (recording is not { } samples || recorder is not null || session is not null)
            return;

        StopPlayback();
        try
        {
            using var devices = new MMDeviceEnumerator();
            playbackDevice = devices.GetDefaultAudioEndpoint(DataFlow.Render, Role.Multimedia);
            if (AudioSession.IsCable(playbackDevice))
                throw new InvalidOperationException("Pilih headphone atau speaker sebagai output default Windows.");

            var current = AudioSession.CreatePlayer(playbackDevice);
            player = current;
            current.PlaybackStopped += (_, args) =>
            {
                if (player != current)
                    return;
                StopPlayback();
                status.Text = args.Exception is { } error ? $"Gagal memutar. {error.Message}" : "Rekaman siap diputar.";
            };
            current.Init(new VoiceRecording(settings is { } effects ? AudioPipeline.Preview(samples, effects) : samples));
            current.Play();
            status.Text = "Memutar rekaman…";
        }
        catch (Exception error)
        {
            StopPlayback();
            status.Text = $"Gagal memutar. {error.Message}";
        }
    }

    private void StopPlayback()
    {
        var current = player;
        player = null;
        current?.Dispose();
        playbackDevice?.Dispose();
        playbackDevice = null;
    }

    private async Task CheckUpdate()
    {
        var update = await AppUpdater.CheckAsync();
        if (update is null)
            return;
        pendingUpdate = update;
        updateLabel.Text = $"Versi {update.Version} tersedia.";
        updateLabel.Visible = updateButton.Visible = true;
    }

    private async Task InstallUpdate()
    {
        if (pendingUpdate is not { } update || !updateButton.Enabled)
            return;
        updateButton.Enabled = false;
        try
        {
            status.Text = "Mengunduh pembaruan…";
            string stage = Path.Combine(Path.GetTempPath(), $"SaringMic-update-{update.Version}");
            if (Directory.Exists(stage))
                Directory.Delete(stage, recursive: true);
            await AppUpdater.DownloadAsync(update, stage);

            StopLive("Memasang pembaruan…");
            StopPlayback();
            if (recorder is not null)
                FinishRecording();
            AppUpdater.LaunchUpdater(stage, AppContext.BaseDirectory.TrimEnd(Path.DirectorySeparatorChar));
            Application.Exit();
        }
        catch (Exception error)
        {
            status.Text = $"Gagal memperbarui. {error.Message}";
            updateButton.Enabled = true;
        }
    }

    private async Task InstallCableDriver()
    {
        if (installingDriver)
            return;
        installingDriver = true;
        UpdateControls();
        try
        {
            status.Text = "Mengunduh VB-CABLE…";
            string zipPath = Path.Combine(Path.GetTempPath(), "VBCABLE_Driver_Pack46.zip");
            const string packageUrl = "https://download.vb-audio.com/Download_CABLE/VBCABLE_Driver_Pack46.zip";
            using (var http = new HttpClient { Timeout = TimeSpan.FromMinutes(3) })
            await using (var stream = await http.GetStreamAsync(packageUrl))
            await using (var file = File.Create(zipPath))
                await stream.CopyToAsync(file);

            string extractDir = Path.Combine(Path.GetTempPath(), "VBCABLE_Driver_Pack46");
            if (Directory.Exists(extractDir))
                Directory.Delete(extractDir, recursive: true);
            ZipFile.ExtractToDirectory(zipPath, extractDir);
            string? setup = Directory.GetFiles(extractDir, "*Setup*.exe", SearchOption.AllDirectories)
                .OrderByDescending(path => path.Contains("x64", StringComparison.OrdinalIgnoreCase))
                .FirstOrDefault();
            if (setup is null)
                throw new FileNotFoundException("Installer VB-CABLE tidak ditemukan dalam paket unduhan.");

            System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(setup)
            {
                UseShellExecute = true, Verb = "runas",
            });
            status.Text = "Selesaikan instalasi VB-CABLE, lalu restart Windows. Setelah kembali, klik Segarkan.";
        }
        catch (Exception error)
        {
            status.Text = $"Gagal memasang VB-CABLE otomatis. Unduh manual dari vb-audio.com/Cable. {error.Message}";
        }
        finally
        {
            installingDriver = false;
            UpdateControls();
        }
    }

    private void UpdateControls()
    {
        bool idle = session is null && recorder is null;
        microphones.Enabled = idle && microphones.Items.Count > 0;
        refresh.Enabled = idle;
        live.Enabled = trayLive.Enabled = session is not null || (idle && Input is not null && cable is not null);
        live.Text = trayLive.Text = session is null ? "Mulai" : "Berhenti";
        record.Enabled = session is null && Input is not null;
        record.Text = recorder is null ? "Mulai Rekam" : "Selesai Rekam";
        original.Enabled = processed.Enabled = idle && recording is not null;
        withoutTone.Visible = Settings.Tone != Tone.Clean;
        withoutTone.Text = Settings.Tone == Tone.Concert ? "Putar Tanpa Vokal Konser" : "Putar Tanpa Studio";
        withoutTone.Enabled = original.Enabled;
        installDriver.Visible = cable is null;
        installDriver.Enabled = cable is null && !installingDriver;
        install.Visible = cable is null;
    }

    private void ShowSettings()
    {
        Show();
        if (WindowState == FormWindowState.Minimized)
            WindowState = FormWindowState.Normal;
        Activate();
    }

    protected override void OnFormClosing(FormClosingEventArgs e)
    {
        base.OnFormClosing(e);
        if (!quitting && e.CloseReason == CloseReason.UserClosing)
        {
            e.Cancel = true;
            Hide();
            if (recorder is not null)
                FinishRecording();
            StopPlayback();
            recording = null;
            status.Text = session is not null ? "Mikrofon virtual aktif." : "Mikrofon virtual berhenti.";
            UpdateControls();
            return;
        }

        if (recorder is not null)
            FinishRecording();
        recordTimer.Dispose();
        StopPlayback();
        StopLive("Mikrofon virtual berhenti.");
        tray.Dispose();
        trayMenu.Dispose();
    }
}
