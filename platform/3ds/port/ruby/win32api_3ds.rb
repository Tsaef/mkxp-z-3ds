# Win32API / MiniFFI pour la 3DS (compatible Ruby 1.8 et 3.x).
#
# Les jeux RPG Maker (Essentials en particulier) appellent des fonctions de DLL
# Windows. Il n'y en a pas sur la console : on renvoie des réponses plausibles pour
# celles qu'Essentials utilise, et 0 pour les autres. Chaque fonction appelée est
# signalée une fois dans le journal, avec la réponse donnée.

module MKXP3DS
  SCREEN_W = 640
  SCREEN_H = 480
  FAKE_HWND = 1

  # Lit une valeur dans un fichier .ini (GetPrivateProfileString).
  def self.ini_value(file, section, key)
    return nil unless file && File.exist?(file.to_s)
    current = nil
    File.open(file.to_s, 'rb') do |f|
      f.each_line do |line|
        line = line.strip
        if line =~ /\A\[(.*)\]\z/
          current = $1
        elsif current && current.downcase == section.to_s.downcase && line =~ /\A([^=]+)=(.*)\z/
          return $2.strip if $1.strip.downcase == key.to_s.downcase
        end
      end
    end
    nil
  end

  def self.write_buffer(buf, data)
    return unless buf.is_a?(String)
    n = [data.size, buf.size].min
    buf[0, n] = data[0, n]
  end

  def self.win32(func, a)
    case func
    when /\AFindWindow/, 'GetActiveWindow', 'GetForegroundWindow', 'GetDesktopWindow',
         'GetFocus', 'GetParent', 'GetWindow'
      FAKE_HWND
    when 'GetCurrentThreadId', 'GetCurrentProcessId', 'GetWindowThreadProcessId'
      1
    when 'GetSystemMetrics'
      { 0 => SCREEN_W, 1 => SCREEN_H, 16 => SCREEN_W, 17 => SCREEN_H }[a[0]] || 0
    when 'GetClientRect', 'GetWindowRect'
      write_buffer(a[1], [0, 0, SCREEN_W, SCREEN_H].pack('l4'))
      1
    when 'GetCursorPos', 'ScreenToClient', 'ClientToScreen'
      1
    when 'GetPrivateProfileString', 'GetPrivateProfileStringA'
      # (section, clé, défaut, tampon, taille, fichier)
      value = ini_value(a[5], a[0], a[1]) || a[2].to_s
      write_buffer(a[3], value + "\0")
      value.size
    when 'WritePrivateProfileString', 'WritePrivateProfileStringA'
      1
    when 'GetUserDefaultLangID', 'GetUserDefaultUILanguage', 'GetSystemDefaultLangID'
      0x040C # français
    when 'SHGetKnownFolderPath', 'SHGetFolderPath', 'SHGetFolderPathA', 'SHGetFolderPathW'
      -1 # échec : Essentials se rabat sur le dossier du jeu
    when 'GetTickCount', 'timeGetTime'
      (Time.now.to_f * 1000).to_i & 0x7fffffff
    when 'MessageBox', 'MessageBoxA', 'MessageBoxW'
      $stderr.puts "[MessageBox] #{a[1]}"
      1
    else
      0
    end
  end
end

class MiniFFI
  @@mkxp3ds_seen = {}

  def initialize(dll, func, *rest)
    @mkxp3ds_dll = dll.to_s
    @mkxp3ds_func = func.to_s
  end

  def call(*args)
    result = MKXP3DS.win32(@mkxp3ds_func, args)
    key = "#{@mkxp3ds_dll}!#{@mkxp3ds_func}"
    unless @@mkxp3ds_seen[key]
      @@mkxp3ds_seen[key] = true
      $stderr.puts "[Win32API 3DS] #{key} -> #{result.inspect}"
    end
    result
  end
  alias Call call
end

Win32API = MiniFFI unless defined?(Win32API)
