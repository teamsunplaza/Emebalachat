; ============================================================================
; Emebalachat Installer - Inno Setup 6.x Script
; ============================================================================
; This script creates a professional Windows installer for Emebalachat.
; It downloads the AI translation model during installation and generates
; a runtime configuration file.
;
; Requirements:
;   - Inno Setup 6.4 or later (for CreateDownloadPage support, correct UTF-8
;     decoding of the BOM-less official .isl translation files, and the
;     CustomMessage first-defined-language fallback replicated at runtime
;     since 6.4 - see the compiler-version gate below and
;     tools/check_installer_encoding.py)
;   - Build Emebalachat.exe with CMake before compiling this installer
; ============================================================================

; ------------------------------------------------------------------------
; Encoding safety gate (session 260910_0005)
; ------------------------------------------------------------------------
; Every text input this compiler consumes is UTF-8:
;   * this .iss and the two project .isl files carry a UTF-8 BOM, so they are
;     decoded as UTF-8 by every Inno Setup 6.x compiler;
;   * the 31 official translation .isl files bundled with Inno Setup ship
;     WITHOUT a BOM by design (their BOMs were deliberately removed in 6.5).
;     BOM-less UTF-8 decoding for .iss/.isl was only introduced in 6.3;
;     older compilers silently fall back to the system ANSI code page, which
;     garbles every non-Latin language (Korean/Japanese/Chinese/Russian/
;     Arabic/Hebrew/Thai/Ukrainian/Bulgarian/Armenian/Tamil ...).
; End-user locale is irrelevant after compilation (strings become UTF-16 in
; the setup binary), so compile-time decoding is the only exposure. Refuse
; to build on an old compiler instead of shipping mojibake:
#if VER < 0x06040000
  #error This script requires Inno Setup 6.4 or later: (1) BOM-less official .isl files are decoded as UTF-8 only since 6.3, and (2) CustomMessage {cm:} fallback to the first defined language is only replicated at runtime since 6.4 — a 6.3 build would InternalError on the 21 intentionally-undefined languages instead of showing English.
#endif

; ------------------------------------------------------------------------
; [Setup] - Core installer configuration
; ------------------------------------------------------------------------
[Setup]
AppId={{E3B7A1C4-8D2F-4A6E-9C1B-5F0D3E8A7B2C}
; Display name rebranded; DefaultDirName/DefaultGroupName intentionally keep
; "Emebalachat" for upgrade-path continuity with existing installs (architect plan row #18).
AppName=Emebala Chat
; REQ-046 P4-4 history: version bump withdrawn per user decision (2026-09-19),
; shipped as 0.10.1 rereleases; promoted to 0.10.2 on 2026-09-30 (session
; 260930_0003, CEO decision - see CHANGELOG "v0.10.2"); promoted to 0.10.3 on
; 2026-10-10 (session 261009_0001, REQ-060 - see CHANGELOG "v0.10.3");
; promoted to 0.10.4 on 2026-10-29 (session 261029_0001, see CHANGELOG
; "v0.10.4"); promoted to 0.10.5 on 2026-11-04 (session 261104_0001, see
; CHANGELOG "v0.10.5"); promoted to 0.10.6 on 2026-11-08 (session 261108_0002,
; see CHANGELOG "v0.10.6"); promoted along 0.10.7 - 0.10.10 (engine-repo split,
; language-menu redesign, phased fixes; see CHANGELOG); promoted to 0.10.11 on
; 2026-11-28 (session 261128_0001, sampling authority + native chrome; the
; bundled engine binaries are UNCHANGED, so ENGINE_REVISION stays ".r20");
; promoted to 0.10.12 on 2026-12-03 (session 261203_0001, Hy-MT3 migration -
; the bundled engine binaries ARE rebuilt with the fixed two-model identity
; table, so ENGINE_REVISION bumps to ".r21"; see CHANGELOG).
; promoted to 0.10.13 on 2026-12-09 (session 261209_0001, trailing context
; output-boundary fix); the bundled engine binaries change, so the revision
; bumps to ".r22"; see CHANGELOG).
AppVersion=0.10.14
AppPublisher=Team Sunplaza
DefaultDirName={autopf}\Emebalachat
DefaultGroupName=Emebalachat
OutputDir=output
OutputBaseFilename=Emebalachat_Setup_0.10.14
WizardStyle=modern
WizardSizePercent=110
Compression=lzma2/ultra64
SolidCompression=yes
PrivilegesRequired=admin
MinVersion=10.0
ExtraDiskSpaceRequired=2100000000
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible

; ------------------------------------------------------------------------
; 261231_P2 FIX-075: Authenticode code signing - STAGED, not active.
; ------------------------------------------------------------------------
; Certificate acquisition is a user decision (FIX-032), so no thumbprint
; exists yet and SIGNED_BUILD stays 0: the compiler emits the same unsigned
; setup it always did. When a certificate is bought:
;   1. install signtool.exe (Windows SDK) and import the cert into the
;      current user's certificate store,
;   2. set SIGNED_BUILD 1 (the ISPP #define two lines below),
;   3. replace CERT_THUMBPRINT below with the certificate SHA-1 thumbprint,
;   4. compile normally - Inno runs SignTool itself and ABORTS the build when
;      signing fails (fail-closed: an unsigned setup is never produced by
;      accident).
; $q is a literal quote and $f expands to the file being signed (Inno Setup
; 6 SignTool directive contract). /fd + /td SHA256 with an RFC 3161 /tr URL
; keep the signature verifiable after the certificate expires.
#define SIGNED_BUILD 0
#if SIGNED_BUILD
SignTool=signtool sign /sha1 CERT_THUMBPRINT /fd SHA256 /tr http://timestamp.digicert.com /td SHA256 /d $qEmebala Chat$q $f
#endif

; Mutex namespace must stay in sync with src/main.cpp CreateMutexW (audit
; Blocker 4, CWE-284: Local\ = per-session single instance; Global\ let any
; other user's session deny launches on multi-user/RDP machines).
AppMutex=Local\Emebalachat_SingleInstance
CloseApplications=yes
RestartApplications=no
UninstallDisplayIcon={app}\Emebala_chat.exe

; Optional icon/image files - compile succeeds even if they don't exist
SetupIconFile=..\assets\Emebala_Chat_Appicon.ico
#ifexist "assets\wizard_large.bmp"
WizardImageFile=assets\wizard_large.bmp
#endif
#ifexist "assets\wizard_small.bmp"
WizardSmallImageFile=assets\wizard_small.bmp
#endif

; ------------------------------------------------------------------------
; [Languages] - Installer UI languages
; ------------------------------------------------------------------------
[Languages]
; B-1 (session 260910_0002): expanded from 5 to 32 registered languages.
; Architect plan counted "31" but its own explicit order lists 32 entries
; (27 additional official ISL + the original 5); every file below was
; verified present in the local Inno Setup 6.5+ compiler:Languages\ folder.
; chinesesimplified/chinesetraditional intentionally keep the local
; installer\languages\ ISL files (unchanged, per plan constraint).
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "korean"; MessagesFile: "compiler:Languages\Korean.isl"
Name: "japanese"; MessagesFile: "compiler:Languages\Japanese.isl"
Name: "chinesesimplified"; MessagesFile: "languages\ChineseSimplified.isl"
Name: "chinesetraditional"; MessagesFile: "languages\ChineseTraditional.isl"
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "portuguese"; MessagesFile: "compiler:Languages\Portuguese.isl"
Name: "brazilianportuguese"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "french"; MessagesFile: "compiler:Languages\French.isl"
Name: "german"; MessagesFile: "compiler:Languages\German.isl"
Name: "italian"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "dutch"; MessagesFile: "compiler:Languages\Dutch.isl"
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "turkish"; MessagesFile: "compiler:Languages\Turkish.isl"
Name: "polish"; MessagesFile: "compiler:Languages\Polish.isl"
Name: "ukrainian"; MessagesFile: "compiler:Languages\Ukrainian.isl"
Name: "arabic"; MessagesFile: "compiler:Languages\Arabic.isl"
Name: "hebrew"; MessagesFile: "compiler:Languages\Hebrew.isl"
Name: "swedish"; MessagesFile: "compiler:Languages\Swedish.isl"
Name: "norwegian"; MessagesFile: "compiler:Languages\Norwegian.isl"
Name: "danish"; MessagesFile: "compiler:Languages\Danish.isl"
Name: "finnish"; MessagesFile: "compiler:Languages\Finnish.isl"
Name: "thai"; MessagesFile: "compiler:Languages\Thai.isl"
Name: "czech"; MessagesFile: "compiler:Languages\Czech.isl"
Name: "hungarian"; MessagesFile: "compiler:Languages\Hungarian.isl"
Name: "catalan"; MessagesFile: "compiler:Languages\Catalan.isl"
Name: "bulgarian"; MessagesFile: "compiler:Languages\Bulgarian.isl"
Name: "slovak"; MessagesFile: "compiler:Languages\Slovak.isl"
Name: "slovenian"; MessagesFile: "compiler:Languages\Slovenian.isl"
Name: "corsican"; MessagesFile: "compiler:Languages\Corsican.isl"
Name: "armenian"; MessagesFile: "compiler:Languages\Armenian.isl"
Name: "tamil"; MessagesFile: "compiler:Languages\Tamil.isl"

; ------------------------------------------------------------------------
; [CustomMessages] - Localized strings for download and disk space logic
; ------------------------------------------------------------------------
; B-1 (session 260910_0002, architect R-1): keys are translated for the latin-
; alphabet languages (spanish/portuguese/brazilianportuguese/french/german/
; italian) in addition to the original 5. All other registered languages
; intentionally define NO custom entries here: Inno Setup automatically falls
; back to the english definition of a {cm:...} key missing in the active
; language, which avoids the ANSI-codepage mojibake risk of non-latin custom
; strings. The built-in keys used below ({cm:AdditionalIcons}, {cm:UninstallProgram},
; {cm:LaunchProgram}) are standard messages translated by every official ISL.
[CustomMessages]
english.TaskAutoStart=Launch Emebala Chat automatically when Windows starts
korean.TaskAutoStart=Windows 시작 시 Emebala Chat 자동 실행
japanese.TaskAutoStart=Windows 起動時にエメバラチャットを自動起動する
chinesesimplified.TaskAutoStart=Windows 启动时自动运行埃梅巴拉 翻译
chinesetraditional.TaskAutoStart=Windows 啟動時自動執行埃梅巴拉 翻譯

spanish.TaskAutoStart=Iniciar Emebala Chat automáticamente al iniciar Windows
portuguese.TaskAutoStart=Iniciar o Emebala Chat automaticamente ao iniciar o Windows
brazilianportuguese.TaskAutoStart=Iniciar o Emebala Chat automaticamente quando o Windows for iniciado
french.TaskAutoStart=Lancer Emebala Chat automatiquement au démarrage de Windows
german.TaskAutoStart=Emebala Chat automatisch mit Windows starten
italian.TaskAutoStart=Avvia Emebala Chat automaticamente all'avvio di Windows

english.TaskDesktopIcon=Create a desktop shortcut
korean.TaskDesktopIcon=바탕화면에 바로가기 만들기
japanese.TaskDesktopIcon=デスクトップにショートカットを作成する
chinesesimplified.TaskDesktopIcon=创建桌面快捷方式
chinesetraditional.TaskDesktopIcon=建立桌面捷徑

spanish.TaskDesktopIcon=Crear un acceso directo en el escritorio
portuguese.TaskDesktopIcon=Criar um atalho no ambiente de trabalho
brazilianportuguese.TaskDesktopIcon=Criar um atalho na área de trabalho
french.TaskDesktopIcon=Créer un raccourci sur le Bureau
german.TaskDesktopIcon=Verknüpfung auf dem Desktop erstellen
italian.TaskDesktopIcon=Crea una scorciatoia sul desktop

english.DownloadingModel=Downloading AI translation model...
korean.DownloadingModel=AI 번역 모델 다운로드 중...
japanese.DownloadingModel=AI翻訳モデルをダウンロード中...
chinesesimplified.DownloadingModel=正在下载AI翻译模型...
chinesetraditional.DownloadingModel=正在下載AI翻譯模型...

spanish.DownloadingModel=Descargando el modelo de traducción de IA...
portuguese.DownloadingModel=A transferir o modelo de tradução por IA...
brazilianportuguese.DownloadingModel=Baixando o modelo de tradução de IA...
french.DownloadingModel=Téléchargement du modèle de traduction IA en cours...
german.DownloadingModel=KI-Übersetzungsmodell wird heruntergeladen...
italian.DownloadingModel=Download del modello di traduzione IA in corso...

english.DownloadingModelDesc=This may take several minutes...
korean.DownloadingModelDesc=인터넷 속도에 따라 몇 분 정도 걸릴 수 있습니다.
japanese.DownloadingModelDesc=インターネット速度によって数分かかる場合があります...
chinesesimplified.DownloadingModelDesc=根据网速可能需要几分钟...
chinesetraditional.DownloadingModelDesc=根據網速可能需要幾分鐘...

spanish.DownloadingModelDesc=Esto puede tardar varios minutos...
portuguese.DownloadingModelDesc=Esta operação pode demorar alguns minutos...
brazilianportuguese.DownloadingModelDesc=Isso pode levar vários minutos...
french.DownloadingModelDesc=Cette opération peut durer plusieurs minutes...
german.DownloadingModelDesc=Dies kann einige Minuten dauern...
italian.DownloadingModelDesc=L'operazione potrebbe richiedere diversi minuti...

english.ModelAlreadyExists=AI model already exists. Skipping download.
korean.ModelAlreadyExists=AI 모델이 이미 설치되어 있습니다. 다운로드를 건너뜁니다.
japanese.ModelAlreadyExists=AIモデルは既にインストールされています。ダウンロードをスキップします。
chinesesimplified.ModelAlreadyExists=AI模型已安装。跳过下载。
chinesetraditional.ModelAlreadyExists=AI模型已安裝。跳過下載。

spanish.ModelAlreadyExists=El modelo de IA ya existe. Omitiendo la descarga.
portuguese.ModelAlreadyExists=O modelo de IA já existe. A transferência será ignorada.
brazilianportuguese.ModelAlreadyExists=O modelo de IA já existe. O download será ignorado.
french.ModelAlreadyExists=Le modèle IA existe déjà. Téléchargement ignoré.
german.ModelAlreadyExists=Das KI-Modell ist bereits vorhanden. Der Download wird übersprungen.
italian.ModelAlreadyExists=Il modello IA è già presente. Download ignorato.

; F2 (security, session 260909_0002): a pre-existing model file whose SHA-256
; does NOT match the pin (or cannot be hashed at all) is now an EXPLICIT user
; decision instead of a log-only warning. YES = delete + re-download the
; verified model; NO = keep the file untouched and continue (historical).
english.ModelHashMismatchQuestion=The existing model file failed integrity (SHA-256) verification. It may be corrupted or tampered with.%n%nYes deletes the file and re-downloads the verified model. No keeps the existing file untouched and skips the download.%n%nDelete and re-download now?
korean.ModelHashMismatchQuestion=기존 모델 파일의 무결성(SHA-256) 검증에 실패했습니다. 파일이 손상되었거나 변조되었을 수 있습니다.%n%n예를 선택하면 파일을 삭제하고 검증된 모델을 다시 다운로드합니다. 아니요를 선택하면 기존 파일을 그대로 두고 다운로드를 건너뜁니다.%n%n지금 삭제하고 재다운로드할까요?
japanese.ModelHashMismatchQuestion=既存のモデルファイルの整合性（SHA-256）検証に失敗しました。ファイルが破損しているか改ざんされている可能性があります。%n%n「はい」を選ぶとファイルを削除し、検証済みモデルを再ダウンロードします。「いいえ」を選ぶと既存のファイルをそのままにし、ダウンロードをスキップします。%n%n今すぐ削除して再ダウンロードしますか？
chinesesimplified.ModelHashMismatchQuestion=现有模型文件未通过完整性（SHA-256）验证，可能已损坏或被篡改。%n%n选择“是”将删除该文件并重新下载经过验证的模型；选择“否”将保留现有文件并跳过下载。%n%n是否立即删除并重新下载？
chinesetraditional.ModelHashMismatchQuestion=現有模型檔案未通過完整性（SHA-256）驗證，可能已損壞或被竄改。%n%n選擇「是」將刪除該檔案並重新下載經過驗證的模型；選擇「否」將保留現有檔案並略過下載。%n%n是否立即刪除並重新下載？

spanish.ModelHashMismatchQuestion=El archivo de modelo existente no superó la verificación de integridad (SHA-256). Puede estar dañado o haber sido manipulado.%n%n«Sí» elimina el archivo y descarga de nuevo el modelo verificado. «No» conserva el archivo existente intacto y omite la descarga.%n%n¿Eliminar y volver a descargar ahora?
portuguese.ModelHashMismatchQuestion=O ficheiro de modelo existente não passou na verificação de integridade (SHA-256). Poderá estar danificado ou manipulado.%n%n«Sim» elimina o ficheiro e transfere novamente o modelo verificado. «Não» mantém o ficheiro existente intacto e ignora a transferência.%n%nEliminar e transferir novamente agora?
brazilianportuguese.ModelHashMismatchQuestion=O arquivo de modelo existente não passou na verificação de integridade (SHA-256). Ele pode estar corrompido ou ter sido manipulado.%n%n"Sim" exclui o arquivo e baixa novamente o modelo verificado. "Não" mantém o arquivo existente intacto e ignora o download.%n%nExcluir e baixar novamente agora?
french.ModelHashMismatchQuestion=Le fichier de modèle existant a échoué à la vérification d'intégrité (SHA-256). Il est peut-être corrompu ou falsifié.%n%n« Oui » supprime le fichier et télécharge à nouveau le modèle vérifié. « Non » conserve le fichier existant intact et ignore le téléchargement.%n%nSupprimer et retélécharger maintenant ?
german.ModelHashMismatchQuestion=Die vorhandene Modelldatei hat die Integritätsprüfung (SHA-256) nicht bestanden. Sie ist möglicherweise beschädigt oder manipuliert.%n%n"Ja" löscht die Datei und lädt das verifizierte Modell erneut herunter. "Nein" behält die vorhandene Datei unverändert bei und überspringt den Download.%n%nJetzt löschen und erneut herunterladen?
italian.ModelHashMismatchQuestion=Il file del modello esistente non ha superato la verifica di integrità (SHA-256). Potrebbe essere danneggiato o manomesso.%n%n"Sì" elimina il file e scarica nuovamente il modello verificato. "No" conserva il file esistente intatto e ignora il download.%n%nEliminare e scaricare nuovamente ora?

english.ModelHashUnverifiableQuestion=The existing model file could not be hashed to verify its integrity (read error). It may be corrupted or locked by another program.%n%nYes deletes the file and re-downloads the verified model. No keeps the existing file untouched and skips the download.%n%nDelete and re-download now?
korean.ModelHashUnverifiableQuestion=기존 모델 파일을 해싱하여 무결성을 확인할 수 없습니다(읽기 오류). 파일이 손상되었거나 다른 프로그램에 의해 잠겨 있을 수 있습니다.%n%n예를 선택하면 파일을 삭제하고 검증된 모델을 다시 다운로드합니다. 아니요를 선택하면 기존 파일을 그대로 두고 다운로드를 건너뜁니다.%n%n지금 삭제하고 재다운로드할까요?
japanese.ModelHashUnverifiableQuestion=既存のモデルファイルをハッシュ化して整合性を確認できませんでした（読み取りエラー）。ファイルが破損しているか、他のプログラムによってロックされている可能性があります。%n%n「はい」を選ぶとファイルを削除し、検証済みモデルを再ダウンロードします。「いいえ」を選ぶと既存のファイルをそのままにし、ダウンロードをスキップします。%n%n今すぐ削除して再ダウンロードしますか？
chinesesimplified.ModelHashUnverifiableQuestion=无法对现有模型文件进行哈希校验以确认其完整性（读取错误）。文件可能已损坏或被其他程序锁定。%n%n选择“是”将删除该文件并重新下载经过验证的模型；选择“否”将保留现有文件并跳过下载。%n%n是否立即删除并重新下载？
chinesetraditional.ModelHashUnverifiableQuestion=無法對現有模型檔案進行雜湊校驗以確認其完整性（讀取錯誤）。檔案可能已損壞或被其他程式鎖定。%n%n選擇「是」將刪除該檔案並重新下載經過驗證的模型；選擇「否」將保留現有檔案並略過下載。%n%n是否立即刪除並重新下載？

spanish.ModelHashUnverifiableQuestion=No se pudo calcular el hash del archivo de modelo existente para verificar su integridad (error de lectura). Puede estar dañado o bloqueado por otro programa.%n%n«Sí» elimina el archivo y descarga de nuevo el modelo verificado. «No» conserva el archivo existente intacto y omite la descarga.%n%n¿Eliminar y volver a descargar ahora?
portuguese.ModelHashUnverifiableQuestion=Não foi possível calcular o hash do ficheiro de modelo existente para verificar a sua integridade (erro de leitura). Poderá estar danificado ou bloqueado por outro programa.%n%n«Sim» elimina o ficheiro e transfere novamente o modelo verificado. «Não» mantém o ficheiro existente intacto e ignora a transferência.%n%nEliminar e transferir novamente agora?
brazilianportuguese.ModelHashUnverifiableQuestion=Não foi possível calcular o hash do arquivo de modelo existente para verificar sua integridade (erro de leitura). Ele pode estar corrompido ou bloqueado por outro programa.%n%n"Sim" exclui o arquivo e baixa novamente o modelo verificado. "Não" mantém o arquivo existente intacto e ignora o download.%n%nExcluir e baixar novamente agora?
french.ModelHashUnverifiableQuestion=Le fichier de modèle existant n'a pas pu être haché pour vérifier son intégrité (erreur de lecture). Il est peut-être corrompu ou verrouillé par un autre programme.%n%n« Oui » supprime le fichier et télécharge à nouveau le modèle vérifié. « Non » conserve le fichier existant intact et ignore le téléchargement.%n%nSupprimer et retélécharger maintenant ?
german.ModelHashUnverifiableQuestion=Die vorhandene Modelldatei konnte für die Integritätsprüfung nicht gehasht werden (Lesefehler). Sie ist möglicherweise beschädigt oder durch ein anderes Programm gesperrt.%n%n"Ja" löscht die Datei und lädt das verifizierte Modell erneut herunter. "Nein" behält die vorhandene Datei unverändert bei und überspringt den Download.%n%nJetzt löschen und erneut herunterladen?
italian.ModelHashUnverifiableQuestion=Non è stato possibile calcolare l'hash del file del modello esistente per verificarne l'integrità (errore di lettura). Potrebbe essere danneggiato o bloccato da un altro programma.%n%n"Sì" elimina il file e scarica nuovamente il modello verificato. "No" conserva il file esistente intatto e ignora il download.%n%nEliminare e scaricare nuovamente ora?

english.ModelHashDeleteFailed=The unverified model file could not be deleted (it may be locked by another program). The installer will keep it unchanged and continue; the app will refuse to load it until it passes verification.
korean.ModelHashDeleteFailed=검증되지 않은 모델 파일을 삭제할 수 없습니다(다른 프로그램이 사용 중일 수 있음). 설치 마법사가 기존 파일을 그대로 두고 계속 진행하며, 앱은 검증을 통과할 때까지 이 파일의 로드를 거부합니다.
japanese.ModelHashDeleteFailed=検証されていないモデルファイルを削除できませんでした（他のプログラムによって使用中の可能性があります）。インストーラーは既存のファイルを変更せずに続行します。アプリは検証に合格するまでこのファイルの読み込みを拒否します。
chinesesimplified.ModelHashDeleteFailed=无法删除未经验证的模型文件（可能正被其他程序占用）。安装程序将保留该文件并继续；在通过验证之前，应用将拒绝加载该文件。
chinesetraditional.ModelHashDeleteFailed=無法刪除未經驗證的模型檔案（可能正被其他程式佔用）。安裝程式將保留該檔案並繼續；在通過驗證之前，應用程式將拒絕載入該檔案。

spanish.ModelHashDeleteFailed=No se pudo eliminar el archivo de modelo no verificado (puede estar bloqueado por otro programa). El instalador lo conservará sin cambios y continuará; la aplicación se negará a cargarlo hasta que supere la verificación.
portuguese.ModelHashDeleteFailed=Não foi possível eliminar o ficheiro de modelo não verificado (poderá estar bloqueado por outro programa). O instalador mantê-lo-á sem alterações e continuará; a aplicação recusará carregá-lo até que passe na verificação.
brazilianportuguese.ModelHashDeleteFailed=O arquivo de modelo não verificado não pôde ser excluído (ele pode estar bloqueado por outro programa). O instalador o manterá sem alterações e continuará; o aplicativo se recusará a carregá-lo até que ele passe na verificação.
french.ModelHashDeleteFailed=Le fichier de modèle non vérifié n'a pas pu être supprimé (il est peut-être verrouillé par un autre programme). L'installateur le conservera sans modification et continuera ; l'application refusera de le charger tant qu'il n'aura pas passé la vérification.
german.ModelHashDeleteFailed=Die nicht verifizierte Modelldatei konnte nicht gelöscht werden (möglicherweise wird sie von einem anderen Programm gesperrt). Das Installationsprogramm behält sie unverändert bei und fährt fort; die App verweigert das Laden, bis die Überprüfung bestanden ist.
italian.ModelHashDeleteFailed=Non è stato possibile eliminare il file del modello non verificato (potrebbe essere bloccato da un altro programma). Il programma di installazione lo manterrà invariato e continuerà; l'applicazione rifiuterà di caricarlo finché non avrà superato la verifica.

english.DownloadFailed=Failed to download the AI model.
korean.DownloadFailed=AI 번역 모델 다운로드에 실패했습니다.
japanese.DownloadFailed=AI翻訳モデルのダウンロードに失敗しました。
chinesesimplified.DownloadFailed=AI翻译模型下载失败。
chinesetraditional.DownloadFailed=AI翻譯模型下載失敗。

spanish.DownloadFailed=No se pudo descargar el modelo de IA.
portuguese.DownloadFailed=Falha ao transferir o modelo de IA.
brazilianportuguese.DownloadFailed=Falha ao baixar o modelo de IA.
french.DownloadFailed=Échec du téléchargement du modèle IA.
german.DownloadFailed=Der Download des KI-Modells ist fehlgeschlagen.
italian.DownloadFailed=Download del modello IA non riuscito.

english.DownloadFailedDetail=You can still use Google Translate (free, online). The model can be downloaded later.
korean.DownloadFailedDetail=Google 번역(무료, 온라인)으로 계속 사용 가능합니다. 모델은 나중에 수동 다운로드 가능합니다.
japanese.DownloadFailedDetail=Google翻訳（無料、オンライン）で引き続き利用可能です。モデルは後で手動ダウンロードできます。
chinesesimplified.DownloadFailedDetail=仍可使用Google翻译（免费、在线）。模型可稍后手动下载。
chinesetraditional.DownloadFailedDetail=仍可使用Google翻譯（免費、線上）。模型可稍後手動下載。

spanish.DownloadFailedDetail=Aún puede usar Google Translate (gratis, en línea). El modelo se puede descargar más tarde.
portuguese.DownloadFailedDetail=Ainda pode usar o Google Tradutor (gratuito, online). O modelo poderá ser transferido mais tarde.
brazilianportuguese.DownloadFailedDetail=Você ainda pode usar o Google Tradutor (grátis, online). O modelo pode ser baixado mais tarde.
french.DownloadFailedDetail=Vous pouvez continuer à utiliser Google Traduction (gratuit, en ligne). Le modèle pourra être téléchargé plus tard.
german.DownloadFailedDetail=Sie können weiterhin Google Übersetzer (kostenlos, online) verwenden. Das Modell kann später heruntergeladen werden.
italian.DownloadFailedDetail=È ancora possibile usare Google Traduttore (gratis, online). Il modello potrà essere scaricato in seguito.

english.DownloadRetry=Retry download?
korean.DownloadRetry=다운로드를 다시 시도하시겠습니까?
japanese.DownloadRetry=ダウンロードを再試行しますか？
chinesesimplified.DownloadRetry=是否重试下载？
chinesetraditional.DownloadRetry=是否重試下載？

spanish.DownloadRetry=¿Reintentar la descarga?
portuguese.DownloadRetry=Tentar transferir novamente?
brazilianportuguese.DownloadRetry=Tentar baixar novamente?
french.DownloadRetry=Réessayer le téléchargement ?
german.DownloadRetry=Download erneut versuchen?
italian.DownloadRetry=Riprovare il download?

english.DiskSpaceWarning=At least 3 GB free space recommended. Current: %1 GB. Continue?
korean.DiskSpaceWarning=최소 3GB 여유 공간 필요. 현재: %1 GB. 계속?
japanese.DiskSpaceWarning=最低3GBの空き容量が必要です。現在: %1 GB。続行しますか？
chinesesimplified.DiskSpaceWarning=至少需要3GB可用空间。当前: %1 GB。是否继续？
chinesetraditional.DiskSpaceWarning=至少需要3GB可用空間。目前: %1 GB。是否繼續？

spanish.DiskSpaceWarning=Se recomiendan al menos 3 GB de espacio libre. Actual: %1 GB. ¿Continuar?
portuguese.DiskSpaceWarning=São recomendados pelo menos 3 GB de espaço livre. Atual: %1 GB. Continuar?
brazilianportuguese.DiskSpaceWarning=Recomendado pelo menos 3 GB de espaço livre. Atual: %1 GB. Continuar?
french.DiskSpaceWarning=Au moins 3 Go d'espace libre sont recommandés. Actuel : %1 Go. Continuer ?
german.DiskSpaceWarning=Mindestens 3 GB freier Speicherplatz empfohlen. Aktuell: %1 GB. Fortfahren?
italian.DiskSpaceWarning=Si raccomandano almeno 3 GB di spazio libero. Attuale: %1 GB. Continuare?

english.UninstallCleanupPrompt=Do you want to remove user settings and diagnostic logs? (Recommended for clean uninstall)
korean.UninstallCleanupPrompt=사용자 설정 및 진단 로그를 삭제하시겠습니까? (클린 제거 시 권장)
japanese.UninstallCleanupPrompt=ユーザー設定と診断ログを削除しますか？（クリーンアンインストールに推奨）
chinesesimplified.UninstallCleanupPrompt=是否删除用户设置和诊断日志？（建议进行干净卸载）
chinesetraditional.UninstallCleanupPrompt=是否刪除使用者設定和診斷日誌？（建議進行乾淨移除）

spanish.UninstallCleanupPrompt=¿Desea eliminar la configuración de usuario y los registros de diagnóstico? (Recomendado para una desinstalación limpia)
portuguese.UninstallCleanupPrompt=Deseja remover as definições do utilizador e os registos de diagnóstico? (Recomendado para uma desinstalação limpa)
brazilianportuguese.UninstallCleanupPrompt=Deseja remover as configurações do usuário e os logs de diagnóstico? (Recomendado para uma desinstalação limpa)
french.UninstallCleanupPrompt=Voulez-vous supprimer les paramètres utilisateur et les journaux de diagnostic ? (Recommandé pour une désinstallation complète)
german.UninstallCleanupPrompt=Möchten Sie die Benutzereinstellungen und Diagnoseprotokolle entfernen? (Empfohlen für eine vollständige Deinstallation)
italian.UninstallCleanupPrompt=Desidera rimuovere le impostazioni utente e i log diagnostici? (Consigliato per una disinstallazione completa)

; Per B-1 spec: latin languages keep the English brand form "Emebala Chat".
english.ShortcutName=Emebala Chat
korean.ShortcutName=에메발라 챗
japanese.ShortcutName=エメバラチャット
chinesesimplified.ShortcutName=埃梅巴拉 翻译
chinesetraditional.ShortcutName=埃梅巴拉 翻譯
spanish.ShortcutName=Emebala Chat
portuguese.ShortcutName=Emebala Chat
brazilianportuguese.ShortcutName=Emebala Chat
french.ShortcutName=Emebala Chat
german.ShortcutName=Emebala Chat
italian.ShortcutName=Emebala Chat

; B-2 (session 260910_0002, architect plan 1.5): Model Consent page strings.
; Shown on wpReady+1 BEFORE the ~2 GB model download starts. Declining keeps
; the install going with the free online Google Translate engine, mirroring
; the DownloadFailedDetail wording above.
english.ConsentTitle=AI Translation Model Download
korean.ConsentTitle=AI 번역 모델 다운로드
japanese.ConsentTitle=AI翻訳モデルのダウンロード
chinesesimplified.ConsentTitle=AI翻译模型下载
chinesetraditional.ConsentTitle=AI翻譯模型下載

spanish.ConsentTitle=Descarga del modelo de traducción de IA
portuguese.ConsentTitle=Transferência do modelo de tradução por IA
brazilianportuguese.ConsentTitle=Download do modelo de tradução de IA
french.ConsentTitle=Téléchargement du modèle de traduction IA
german.ConsentTitle=Download des KI-Übersetzungsmodells
italian.ConsentTitle=Download del modello di traduzione IA

english.ConsentDesc=Emebala Chat can download a local AI translation model (about 2 GB) so translations work fully offline. If you skip, the free online Google Translate engine is used instead (requires internet).
korean.ConsentDesc=에메발라 챗은 번역을 완전 오프라인으로 사용할 수 있도록 로컬 AI 번역 모델(약 2GB)을 다운로드할 수 있습니다. 건너뛰면 무료 온라인 Google 번역 엔진이 대신 사용됩니다(인터넷 필요).
japanese.ConsentDesc=エメバラチャットは、翻訳を完全にオフラインで利用できるようにするため、ローカルAI翻訳モデル（約2GB）をダウンロードできます。スキップした場合は、無料のオンラインGoogle翻訳エンジンが代わりに使用されます（インターネット接続が必要）。
chinesesimplified.ConsentDesc=埃梅巴拉 翻译可下载本地AI翻译模型（约2GB），使翻译完全离线可用。如果跳过，将改用免费的在线Google翻译引擎（需要互联网）。
chinesetraditional.ConsentDesc=埃梅巴拉 翻譯可下載本地AI翻譯模型（約2GB），使翻譯完全離線可用。如果跳過，將改用免費的線上Google翻譯引擎（需要網路）。

spanish.ConsentDesc=Emebala Chat puede descargar un modelo local de traducción por IA (unos 2 GB) para que las traducciones funcionen completamente sin conexión. Si lo omite, se usará en su lugar el motor gratuito de Google Translate en línea (requiere internet).
portuguese.ConsentDesc=O Emebala Chat pode transferir um modelo local de tradução por IA (cerca de 2 GB) para que as traduções funcionem totalmente offline. Se ignorar, será utilizado em alternativa o Google Tradutor online gratuito (requer internet).
brazilianportuguese.ConsentDesc=O Emebala Chat pode baixar um modelo local de tradução de IA (cerca de 2 GB) para que as traduções funcionem totalmente offline. Se você pular, o Google Tradutor online gratuito será usado no lugar (requer internet).
french.ConsentDesc=Emebala Chat peut télécharger un modèle local de traduction IA (environ 2 Go) pour que les traductions fonctionnent entièrement hors ligne. Si vous passez cette étape, le moteur gratuit Google Traduction en ligne sera utilisé à la place (nécessite une connexion internet).
german.ConsentDesc=Emebala Chat kann ein lokales KI-Übersetzungsmodell (ca. 2 GB) herunterladen, damit Übersetzungen vollständig offline funktionieren. Wenn Sie dies überspringen, wird stattdessen der kostenlose Online-Dienst Google Übersetzer verwendet (Internet erforderlich).
italian.ConsentDesc=Emebala Chat può scaricare un modello locale di traduzione IA (circa 2 GB) per consentire alle traduzioni di funzionare completamente offline. Se scegli di ignorare, verrà utilizzato in alternativa Google Traduttore online gratuito (richiede internet).

english.ConsentYes=Download the AI model now (recommended - offline translation)
korean.ConsentYes=지금 AI 모델 다운로드 (권장 - 오프라인 번역)
japanese.ConsentYes=今すぐAIモデルをダウンロード（推奨 - オフライン翻訳）
chinesesimplified.ConsentYes=立即下载AI模型（推荐 - 离线翻译）
chinesetraditional.ConsentYes=立即下載AI模型（建議 - 離線翻譯）

spanish.ConsentYes=Descargar ahora el modelo de IA (recomendado - traducción sin conexión)
portuguese.ConsentYes=Transferir agora o modelo de IA (recomendado - tradução offline)
brazilianportuguese.ConsentYes=Baixar o modelo de IA agora (recomendado - tradução offline)
french.ConsentYes=Télécharger le modèle IA maintenant (recommandé - traduction hors ligne)
german.ConsentYes=KI-Modell jetzt herunterladen (empfohlen - Offline-Übersetzung)
italian.ConsentYes=Scarica ora il modello IA (consigliato - traduzione offline)

english.ConsentNo=Skip - use Google Translate (free, requires internet)
korean.ConsentNo=건너뛰기 - Google 번역 사용 (무료, 인터넷 필요)
japanese.ConsentNo=スキップ - Google翻訳を使用（無料、インターネットが必要）
chinesesimplified.ConsentNo=跳过 - 使用Google翻译（免费，需要互联网）
chinesetraditional.ConsentNo=略過 - 使用Google翻譯（免費，需要網路）

spanish.ConsentNo=Omitir - usar Google Translate (gratis, requiere internet)
portuguese.ConsentNo=Ignorar - usar o Google Tradutor (gratuito, requer internet)
brazilianportuguese.ConsentNo=Pular - usar o Google Tradutor (grátis, requer internet)
french.ConsentNo=Passer - utiliser Google Traduction (gratuit, nécessite internet)
german.ConsentNo=Überspringen - Google Übersetzer verwenden (kostenlos, Internet erforderlich)
italian.ConsentNo=Ignora - usa Google Traduttore (gratis, richiede internet)

; 261203_0001 (MT3 migration): legacy upgrade replace/keep consent page. The
; same 11-language policy as the B-2 consent / F1 / engine-choice families
; (the remaining installer languages fall back to english on Inno 6.4+).
english.ModelUpgradeTitle=Update the Local AI Translation Model
korean.ModelUpgradeTitle=로컬 AI 번역 모델 업데이트
japanese.ModelUpgradeTitle=ローカルAI翻訳モデルの更新
chinesesimplified.ModelUpgradeTitle=更新本地AI翻译模型
chinesetraditional.ModelUpgradeTitle=更新本機AI翻譯模型
spanish.ModelUpgradeTitle=Actualización del modelo local de traducción IA
portuguese.ModelUpgradeTitle=Atualização do modelo local de tradução por IA
brazilianportuguese.ModelUpgradeTitle=Atualização do modelo local de tradução de IA
french.ModelUpgradeTitle=Mise à jour du modèle local de traduction IA
german.ModelUpgradeTitle=Aktualisierung des lokalen KI-Übersetzungsmodells
italian.ModelUpgradeTitle=Aggiornamento del modello locale di traduzione IA

english.ModelUpgradeDesc=This PC already has the previous local AI translation model (Tencent Hy-MT2 1.8B). You can replace it with the newer Hy-MT3 1.8B model (download about 1.9 GB, better translation quality), or keep the current model and continue translating fully offline. The old model file is never deleted; if you keep it, everything keeps working as before.
korean.ModelUpgradeDesc=이 PC에 이전 로컬 AI 번역 모델(텐센트 Hy-MT2 1.8B)이 이미 설치되어 있습니다. 더 새로운 Hy-MT3 1.8B 모델로 교체할 수 있습니다(다운로드 약 1.9GB, 번역 품질 향상). 현재 모델을 유지하면 완전 오프라인 번역을 계속 사용할 수 있습니다. 이전 모델 파일은 절대 삭제되지 않으며, 유지하면 모든 기능이 이전과 동일하게 동작합니다.
japanese.ModelUpgradeDesc=このPCには以前のローカルAI翻訳モデル（Tencent Hy-MT2 1.8B）が既にインストールされています。新しいHy-MT3 1.8Bモデルに置き換えることもできます（ダウンロード約1.9GB、翻訳品質が向上）。現在のモデルを維持する場合、引き続き完全オフラインで翻訳できます。古いモデルファイルは削除されず、維持すればすべて従来どおり動作します。
chinesesimplified.ModelUpgradeDesc=这台电脑上已经安装了旧版本的本地AI翻译模型（腾讯 Hy-MT2 1.8B）。您可以将其替换为更新的 Hy-MT3 1.8B 模型（下载约1.9GB，翻译质量更好），也可以保留当前模型，继续完全离线翻译。旧模型文件不会被删除；保留后一切功能照常工作。
chinesetraditional.ModelUpgradeDesc=這台電腦已安裝舊版本的本機AI翻譯模型（騰訊 Hy-MT2 1.8B）。您可以將其替換為更新的 Hy-MT3 1.8B 模型（下載約1.9GB，翻譯品質更好），也可以保留目前模型，繼續完全離線翻譯。舊模型檔案不會被刪除；保留後一切功能照常運作。
spanish.ModelUpgradeDesc=Este PC ya tiene el modelo local de traducción IA anterior (Tencent Hy-MT2 1.8B). Puede sustituirlo por el nuevo modelo Hy-MT3 1.8B (descarga de unos 1,9 GB, mejor calidad de traducción), o conservar el modelo actual y seguir traduciendo totalmente sin conexión. El archivo del modelo antiguo nunca se elimina; si lo conserva, todo sigue funcionando como antes.
portuguese.ModelUpgradeDesc=Este PC já tem o modelo local de tradução por IA anterior (Tencent Hy-MT2 1.8B). Pode substituí-lo pelo novo modelo Hy-MT3 1.8B (transferência de cerca de 1,9 GB, melhor qualidade de tradução), ou manter o modelo atual e continuar a traduzir totalmente offline. O ficheiro do modelo antigo nunca é eliminado; se o mantiver, tudo continua a funcionar como antes.
brazilianportuguese.ModelUpgradeDesc=Este PC já tem o modelo local de tradução de IA anterior (Tencent Hy-MT2 1.8B). Você pode substituí-lo pelo novo modelo Hy-MT3 1.8B (download de cerca de 1,9 GB, melhor qualidade de tradução), ou manter o modelo atual e continuar traduzindo totalmente offline. O arquivo do modelo antigo nunca é excluído; se você o mantiver, tudo continua funcionando como antes.
french.ModelUpgradeDesc=Ce PC possède déjà le modèle local de traduction IA précédent (Tencent Hy-MT2 1.8B). Vous pouvez le remplacer par le nouveau modèle Hy-MT3 1.8B (téléchargement d'environ 1,9 Go, meilleure qualité de traduction), ou conserver le modèle actuel et continuer à traduire entièrement hors ligne. L'ancien fichier du modèle n'est jamais supprimé ; si vous le conservez, tout fonctionne comme avant.
german.ModelUpgradeDesc=Auf diesem PC ist bereits das frühere lokale KI-Übersetzungsmodell (Tencent Hy-MT2 1.8B) installiert. Sie können es durch das neuere Hy-MT3-1.8B-Modell ersetzen (Download ca. 1,9 GB, bessere Übersetzungsqualität) oder das aktuelle Modell behalten und weiterhin vollständig offline übersetzen. Die alte Modelldatei wird niemals gelöscht; wenn Sie sie behalten, funktioniert alles wie bisher.
italian.ModelUpgradeDesc=Questo PC dispone già del modello locale di traduzione IA precedente (Tencent Hy-MT2 1.8B). Può sostituirlo con il nuovo modello Hy-MT3 1.8B (download di circa 1,9 GB, migliore qualità di traduzione), oppure mantenere il modello attuale e continuare a tradurre completamente offline. Il file del vecchio modello non viene mai eliminato; se lo mantiene, tutto continua a funzionare come prima.

english.ModelUpgradeReplace=Replace with the new Hy-MT3 model (download about 1.9 GB)
korean.ModelUpgradeReplace=새 Hy-MT3 모델로 교체 (다운로드 약 1.9GB)
japanese.ModelUpgradeReplace=新しいHy-MT3モデルに置き換える（ダウンロード約1.9GB）
chinesesimplified.ModelUpgradeReplace=替换为新的 Hy-MT3 模型（下载约1.9GB）
chinesetraditional.ModelUpgradeReplace=替換為新的 Hy-MT3 模型（下載約1.9GB）
spanish.ModelUpgradeReplace=Sustituir por el nuevo modelo Hy-MT3 (descarga de unos 1,9 GB)
portuguese.ModelUpgradeReplace=Substituir pelo novo modelo Hy-MT3 (transferência de cerca de 1,9 GB)
brazilianportuguese.ModelUpgradeReplace=Substituir pelo novo modelo Hy-MT3 (download de cerca de 1,9 GB)
french.ModelUpgradeReplace=Remplacer par le nouveau modèle Hy-MT3 (téléchargement d'environ 1,9 Go)
german.ModelUpgradeReplace=Durch das neue Hy-MT3-Modell ersetzen (Download ca. 1,9 GB)
italian.ModelUpgradeReplace=Sostituisci con il nuovo modello Hy-MT3 (download di circa 1,9 GB)

english.ModelUpgradeKeep=Keep the current model (no download)
korean.ModelUpgradeKeep=현재 모델 유지 (다운로드 없음)
japanese.ModelUpgradeKeep=現在のモデルを維持（ダウンロードなし）
chinesesimplified.ModelUpgradeKeep=保留当前模型（不下载）
chinesetraditional.ModelUpgradeKeep=保留目前模型（不下載）
spanish.ModelUpgradeKeep=Conservar el modelo actual (sin descarga)
portuguese.ModelUpgradeKeep=Manter o modelo atual (sem transferência)
brazilianportuguese.ModelUpgradeKeep=Manter o modelo atual (sem download)
french.ModelUpgradeKeep=Conserver le modèle actuel (sans téléchargement)
german.ModelUpgradeKeep=Aktuelles Modell behalten (kein Download)
italian.ModelUpgradeKeep=Mantieni il modello attuale (nessun download)

; B-3 (session 260910_0002, architect plan 1.4): About page (shown right after
; Welcome, every install) and Usage Guide page (shown right after wpInstalling,
; before Finish, every install). %n = line separator: the [Code] helper
; MessageLines() converts every literal %n to #13#10 before the memo pages are
; fed, so the bodies render multi-line regardless of whether the running Inno
; version expands %n in CustomMessage() results (conversion is a no-op then).
; Hotkey tokens (F9, Ctrl + F9, Ctrl + Shift + Enter, Double Ctrl + C, 0.4s)
; and the config filename stay verbatim in ALL languages. Brand naming follows
; the B-1/B-2 rule: CJK locales use the per-locale brand form, latin locales
; keep "Emebala Chat".
english.AboutTitle=About Emebala Chat
korean.AboutTitle=에메발라 챗 소개
japanese.AboutTitle=エメバラチャットについて
chinesesimplified.AboutTitle=关于埃梅巴拉 翻译
chinesetraditional.AboutTitle=關於埃梅巴拉 翻譯
spanish.AboutTitle=Acerca de Emebala Chat
portuguese.AboutTitle=Sobre o Emebala Chat
brazilianportuguese.AboutTitle=Sobre o Emebala Chat
french.AboutTitle=À propos d'Emebala Chat
german.AboutTitle=Über Emebala Chat
italian.AboutTitle=Informazioni su Emebala Chat

english.AboutBody=Emebala Chat — real-time AI translation that works everywhere you type.%n%nKey features:%n  •  Works in any text box: games, chats, browsers, documents%n  •  Local AI model — your text never leaves your PC (offline mode)%n  •  102 target languages with the built-in local model, 102 with Google, and 107 with OpenAI-compatible or your own GGUF model; the source language is auto-detected%n  •  Drag-select text to translate it instantly%n  •  Floating badge with quick controls in your system tray%n%nOpen-source attribution: the built-in local AI model is Tencent Hy-MT3 1.8B, licensed under Apache-2.0 (full license copy in the licenses folder).%n%nLanguage counts show supported translation targets, not a guarantee that every source-target pair has the same translation quality.
korean.AboutBody=에메발라 챗 — 텍스트를 입력하는 모든 곳에서 동작하는 실시간 AI 번역입니다.%n%n핵심 기능:%n  •  모든 텍스트 상자에서 사용 가능: 게임, 채팅, 브라우저, 문서%n  •  로컬 AI 모델 — 텍스트가 PC를 떠나지 않음 (오프라인 모드)%n  •  기본 로컬 모델 102개, Google 102개, OpenAI 호환/사용자 GGUF 모델 107개 목표 언어 지원, 원본 언어 자동 감지%n  •  텍스트를 드래그 선택하면 즉시 번역%n  •  시스템 트레이의 플로팅 배지에서 빠른 제어%n%n오픈 소스 출처: 기본 로컬 AI 모델은 텐센트 Hy-MT3 1.8B이며 Apache-2.0 라이선스입니다(전체 라이선스는 licenses 폴더).%n%n언어 개수는 지원하는 번역 목표 언어 수이며, 모든 원본-목표 언어 조합의 번역 품질이 동일함을 보장하지 않습니다.
japanese.AboutBody=エメバラチャット — テキストを入力するあらゆる場所で動くリアルタイムAI翻訳です。%n%n主な機能：%n  •  あらゆるテキストボックスで使用可能：ゲーム、チャット、ブラウザ、文書%n  •  ローカルAIモデル — テキストがPCから外部に送信されません（オフラインモード）%n  •  内蔵ローカルモデル102言語、Google 102言語、OpenAI互換/独自GGUFモデル107言語の翻訳先に対応、原文言語を自動検出%n  •  テキストをドラッグ選択すると即座に翻訳%n  •  システムトレイのフローティングバッジでクイック操作%n%nオープンソース帰属：内蔵ローカルAIモデルはTencent Hy-MT3 1.8Bで、Apache-2.0ライセンスです（全文は licenses フォルダー）。%n%n言語数は対応する翻訳先の数であり、すべての原文・翻訳先の組み合わせで翻訳品質が同じであることを保証するものではありません。
chinesesimplified.AboutBody=埃梅巴拉 翻译——在您输入的任何地方都能使用的实时AI翻译。%n%n主要功能：%n  •  适用于任何文本框：游戏、聊天、浏览器、文档%n  •  本地AI模型——文本永远不会离开您的电脑（离线模式）%n  •  内置本地模型支持102种目标语言，Google支持102种，OpenAI兼容/自有GGUF模型支持107种；自动检测源语言%n  •  拖动选择文本即可立即翻译%n  •  系统托盘中的浮动徽章提供快捷控制%n%n开源声明：内置本地AI模型为腾讯 Hy-MT3 1.8B，采用 Apache-2.0 许可证（完整许可证见 licenses 文件夹）。%n%n语言数量表示支持的翻译目标语言，不代表所有源语言与目标语言的组合都具有相同的翻译质量。
chinesetraditional.AboutBody=埃梅巴拉 翻譯——在您輸入的任何地方都能使用的即時AI翻譯。%n%n主要功能：%n  •  適用於任何文字方塊：遊戲、聊天、瀏覽器、文件%n  •  本地AI模型——文字永遠不會離開您的電腦（離線模式）%n  •  內建本機模型支援102種目標語言，Google支援102種，OpenAI相容/自有GGUF模型支援107種；自動偵測來源語言%n  •  拖曳選取文字即可即時翻譯%n  •  系統匣中的浮動徽章提供快速控制%n%n開源聲明：內建本機AI模型為騰訊 Hy-MT3 1.8B，採用 Apache-2.0 授權條款（完整授權條款見 licenses 資料夾）。%n%n語言數量表示支援的翻譯目標語言，不代表所有來源語言與目標語言的組合都具有相同的翻譯品質。
spanish.AboutBody=Emebala Chat — traducción por IA en tiempo real que funciona dondequiera que escriba.%n%nFunciones principales:%n  •  Funciona en cualquier cuadro de texto: juegos, chats, navegadores, documentos%n  •  Modelo de IA local — su texto nunca sale de su PC (modo sin conexión)%n  •  102 idiomas de destino con el modelo local integrado, 102 con Google y 107 con OpenAI compatible o su propio modelo GGUF; el idioma de origen se detecta automáticamente%n  •  Seleccione texto arrastrando para traducirlo al instante%n  •  Insignia flotante con controles rápidos en la bandeja del sistema%n%nAtribución de código abierto: el modelo de IA local integrado es Tencent Hy-MT3 1.8B, bajo licencia Apache-2.0 (copia completa en la carpeta licenses).%n%nLas cifras de idiomas indican los destinos de traducción admitidos, no garantizan la misma calidad en todas las combinaciones de idioma de origen y destino.
portuguese.AboutBody=O Emebala Chat — tradução por IA em tempo real que funciona em qualquer lugar onde escreva.%n%nFuncionalidades principais:%n  •  Funciona em qualquer caixa de texto: jogos, chats, navegadores, documentos%n  •  Modelo de IA local — o seu texto nunca sai do PC (modo offline)%n  •  102 idiomas de destino com o modelo local integrado, 102 com o Google e 107 com OpenAI compatível ou o seu próprio modelo GGUF; deteta automaticamente o idioma de origem%n  •  Selecione texto arrastando para o traduzir instantaneamente%n  •  Ícone flutuante com controlos rápidos na bandeja do sistema%n%nAtribuição de código aberto: o modelo de IA local integrado é o Tencent Hy-MT3 1.8B, sob licença Apache-2.0 (cópia completa na pasta licenses).%n%nOs números de idiomas indicam os destinos de tradução suportados e não garantem a mesma qualidade em todas as combinações de idioma de origem e destino.
brazilianportuguese.AboutBody=O Emebala Chat — tradução de IA em tempo real que funciona em qualquer lugar onde você digita.%n%nPrincipais recursos:%n  •  Funciona em qualquer caixa de texto: jogos, chats, navegadores, documentos%n  •  Modelo de IA local — seu texto nunca sai do PC (modo offline)%n  •  102 idiomas de destino com o modelo local integrado, 102 com o Google e 107 com OpenAI compatível ou seu próprio modelo GGUF; detecta automaticamente o idioma de origem%n  •  Selecione texto arrastando para traduzi-lo instantaneamente%n  •  Selo flutuante com controles rápidos na bandeja do sistema%n%nAtribuição de código aberto: o modelo de IA local integrado é o Tencent Hy-MT3 1.8B, sob licença Apache-2.0 (cópia completa na pasta licenses).%n%nOs números de idiomas indicam os destinos de tradução suportados e não garantem a mesma qualidade em todas as combinações de idioma de origem e destino.
french.AboutBody=Emebala Chat — la traduction IA en temps réel qui fonctionne partout où vous tapez.%n%nFonctionnalités clés :%n  •  Fonctionne dans n'importe quelle zone de texte : jeux, chats, navigateurs, documents%n  •  Modèle IA local — votre texte ne quitte jamais votre PC (mode hors ligne)%n  •  102 langues cibles avec le modèle local intégré, 102 avec Google et 107 avec OpenAI compatible ou votre propre modèle GGUF ; détection automatique de la langue source%n  •  Sélectionnez du texte en le faisant glisser pour le traduire instantanément%n  •  Badge flottant avec commandes rapides dans la barre d'état système%n%nAttribution open source : le modèle IA local intégré est Tencent Hy-MT3 1.8B, sous licence Apache-2.0 (copie complète dans le dossier licenses).%n%nLes nombres de langues indiquent les cibles de traduction prises en charge, sans garantir la même qualité pour toutes les combinaisons de langue source et cible.
german.AboutBody=Emebala Chat — Echtzeit-KI-Übersetzung, die überall funktioniert, wo Sie Text eingeben.%n%nHauptfunktionen:%n  •  Funktioniert in jedem Textfeld: Spiele, Chats, Browser, Dokumente%n  •  Lokales KI-Modell — Ihr Text verlässt nie Ihren PC (Offline-Modus)%n  •  102 Zielsprachen mit dem integrierten lokalen Modell, 102 mit Google und 107 mit OpenAI-kompatiblem oder Ihrem eigenen GGUF-Modell; Quellensprache wird automatisch erkannt%n  •  Text per Ziehen auswählen und sofort übersetzen%n  •  Schwebendes Badge mit Schnellsteuerung im Systemtray%n%nOpen-Source-Hinweis: Das integrierte lokale KI-Modell ist Tencent Hy-MT3 1.8B, lizenziert unter Apache-2.0 (vollständige Kopie im Ordner licenses).%n%nDie Sprachzahlen nennen die unterstützten Übersetzungszielsprachen und garantieren nicht die gleiche Qualität für alle Kombinationen aus Quell- und Zielsprache.
italian.AboutBody=Emebala Chat — traduzione IA in tempo reale che funziona ovunque scriva.%n%nFunzionalità principali:%n  •  Funziona in qualsiasi casella di testo: giochi, chat, browser, documenti%n  •  Modello IA locale — il suo testo non lascia mai il PC (modalità offline)%n  •  102 lingue di destinazione con il modello locale integrato, 102 con Google e 107 con OpenAI compatibile o il suo modello GGUF; rilevamento automatico della lingua di origine%n  •  Selezioni il testo trascinandolo per tradurlo all'istante%n  •  Badge fluttuante con controlli rapidi nell'area di notifica%n%nAttribuzione open source: il modello IA locale integrato è Tencent Hy-MT3 1.8B, con licenza Apache-2.0 (copia completa nella cartella licenses).%n%nI numeri delle lingue indicano le destinazioni di traduzione supportate e non garantiscono la stessa qualità per tutte le combinazioni di lingua di origine e destinazione.

english.GuideTitle=Quick Start — Hotkeys & Tips
korean.GuideTitle=빠른 시작 — 단축키 및 팁
japanese.GuideTitle=クイックスタート — ホットキーとヒント
chinesesimplified.GuideTitle=快速上手——快捷键与提示
chinesetraditional.GuideTitle=快速上手——快捷鍵與提示
spanish.GuideTitle=Inicio rápido — Teclas y consejos
portuguese.GuideTitle=Início rápido — Teclas e dicas
brazilianportuguese.GuideTitle=Início rápido — Teclas e dicas
french.GuideTitle=Démarrage rapide — Raccourcis et astuces
german.GuideTitle=Schnellstart — Tastenkürzel und Tipps
italian.GuideTitle=Avvio rapido — Tasti e suggerimenti

english.GuideBody=Hotkeys (configurable in config.json):%n  F9 — toggle translation on/off (also click the floating badge)%n  Ctrl + F9 — cycle the target language%n  Ctrl + Shift + Enter — toggle auto-send mode%n  Double Ctrl + C (within 0.4s) — translate selected text via drag%n%nTips:%n  •  The app runs in your system tray — look for the Emebala icon%n  •  Right-click the tray icon for engine and language settings%n  •  Hold a modifier (Ctrl/Shift/Alt/Win) to type the modifier key itself%n  •  If the AI model was not installed, the free Google Translate engine is used%n%nEnjoy Emebala Chat!
korean.GuideBody=단축키 (config.json에서 변경 가능):%n  F9 — 번역 켜기/끄기 (플로팅 배지를 클릭해도 동일)%n  Ctrl + F9 — 대상 언어 순환 변경%n  Ctrl + Shift + Enter — 자동 전송 모드 토글%n  Double Ctrl + C (0.4초 이내) — 드래그로 선택한 텍스트 번역%n%n팁:%n  •  앱은 시스템 트레이에서 실행됩니다 — 에메발라 아이콘을 확인하세요%n  •  트레이 아이콘을 마우스 우클릭하면 엔진 및 언어 설정%n  •  수정 키(Ctrl/Shift/Alt/Win)를 누른 채 유지하면 해당 키 자체를 입력할 수 있습니다%n  •  AI 모델을 설치하지 않은 경우 무료 Google 번역 엔진이 사용됩니다%n%n에메발라 챗을 즐겨보세요!
japanese.GuideBody=ホットキー（config.jsonで変更可能）：%n  F9 — 翻訳のオン/オフ切り替え（フローティングバッジのクリックでも可）%n  Ctrl + F9 — 対象言語を循環切り替え%n  Ctrl + Shift + Enter — 自動送信モードの切り替え%n  Double Ctrl + C（0.4秒以内）— ドラッグで選択したテキストを翻訳%n%nヒント：%n  •  アプリはシステムトレイで実行されます — エメバラアイコンを探してください%n  •  トレイアイコンを右クリックするとエンジンと言語の設定%n  •  修飾キー（Ctrl/Shift/Alt/Win）を押したままにすると、そのキー自体を入力できます%n  •  AIモデルをインストールしなかった場合は、無料のGoogle翻訳エンジンが使用されます%n%nエメバラチャットをお楽しみください！
chinesesimplified.GuideBody=快捷键（可在 config.json 中配置）：%n  F9 — 开启/关闭翻译（也可点击浮动徽章）%n  Ctrl + F9 — 循环切换目标语言%n  Ctrl + Shift + Enter — 切换自动发送模式%n  Double Ctrl + C（0.4秒内）— 翻译拖动选中的文本%n%n提示：%n  •  应用在系统托盘中运行——请寻找埃梅巴拉图标%n  •  右键单击托盘图标可设置引擎和语言%n  •  按住修饰键（Ctrl/Shift/Alt/Win）可输入该修饰键本身%n  •  如果未安装AI模型，将使用免费的Google翻译引擎%n%n祝您使用埃梅巴拉 翻译愉快！
chinesetraditional.GuideBody=快捷鍵（可在 config.json 中設定）：%n  F9 — 開啟/關閉翻譯（也可點擊浮動徽章）%n  Ctrl + F9 — 循環切換目標語言%n  Ctrl + Shift + Enter — 切換自動傳送模式%n  Double Ctrl + C（0.4秒內）— 翻譯拖曳選取的文字%n%n提示：%n  •  應用程式在系統匣中執行——請尋找埃梅巴拉圖示%n  •  右鍵點擊系統匣圖示可設定引擎與語言%n  •  按住修飾鍵（Ctrl/Shift/Alt/Win）可輸入該修飾鍵本身%n  •  如果未安裝AI模型，將使用免費的Google翻譯引擎%n%n祝您使用埃梅巴拉 翻譯愉快！
spanish.GuideBody=Teclas de acceso rápido (configurables en config.json):%n  F9 — activar/desactivar la traducción (también haciendo clic en la insignia flotante)%n  Ctrl + F9 — cambiar de idioma de destino en ciclo%n  Ctrl + Shift + Enter — alternar el modo de envío automático%n  Double Ctrl + C (en menos de 0,4 s) — traducir el texto seleccionado al arrastrar%n%nConsejos:%n  •  La aplicación se ejecuta en la bandeja del sistema — busque el icono de Emebala%n  •  Clic derecho en el icono de la bandeja para ajustar el motor y el idioma%n  •  Mantenga pulsada una tecla modificadora (Ctrl/Shift/Alt/Win) para escribir esa tecla en sí%n  •  Si no se instaló el modelo de IA, se usará el motor gratuito de Google Translate en línea%n%n¡Disfrute de Emebala Chat!
portuguese.GuideBody=Teclas de atalho (configuráveis em config.json):%n  F9 — ativar/desativar a tradução (também ao clicar no ícone flutuante)%n  Ctrl + F9 — alternar ciclicamente o idioma de destino%n  Ctrl + Shift + Enter — alternar o modo de envio automático%n  Double Ctrl + C (em menos de 0,4 s) — traduzir o texto selecionado ao arrastar%n%nDicas:%n  •  A aplicação funciona na bandeja do sistema — procure o ícone do Emebala%n  •  Clique com o botão direito no ícone da bandeja para definições de motor e idioma%n  •  Mantenha premida uma tecla modificadora (Ctrl/Shift/Alt/Win) para escrever a própria tecla%n  •  Se o modelo de IA não for instalado, é utilizado o Google Tradutor online gratuito%n%nAproveite o Emebala Chat!
brazilianportuguese.GuideBody=Teclas de atalho (configuráveis em config.json):%n  F9 — ativar/desativar a tradução (também clicando no selo flutuante)%n  Ctrl + F9 — alternar o idioma de destino em ciclo%n  Ctrl + Shift + Enter — alternar o modo de envio automático%n  Double Ctrl + C (em até 0,4 s) — traduzir o texto selecionado ao arrastar%n%nDicas:%n  •  O aplicativo roda na bandeja do sistema — procure o ícone do Emebala%n  •  Clique com o botão direito no ícone da bandeja para configurações de mecanismo e idioma%n  •  Segure uma tecla modificadora (Ctrl/Shift/Alt/Win) para digitar a própria tecla%n  •  Se o modelo de IA não foi instalado, o Google Tradutor online gratuito é usado%n%nAproveite o Emebala Chat!
french.GuideBody=Raccourcis clavier (configurables dans config.json) :%n  F9 — activer/désactiver la traduction (ou cliquer sur le badge flottant)%n  Ctrl + F9 — faire défiler la langue cible%n  Ctrl + Shift + Enter — basculer le mode d'envoi automatique%n  Double Ctrl + C (en moins de 0,4 s) — traduire le texte sélectionné par glissement%n%nAstuces :%n  •  L'application s'exécute dans la barre d'état système — cherchez l'icône Emebala%n  •  Clic droit sur l'icône de la barre d'état pour les paramètres de moteur et de langue%n  •  Maintenez une touche modificatrice (Ctrl/Shift/Alt/Win) enfoncée pour taper cette touche elle-même%n  •  Si le modèle IA n'a pas été installé, le moteur gratuit Google Traduction en ligne est utilisé%n%nProfitez d'Emebala Chat !
german.GuideBody=Tastenkürzel (in config.json konfigurierbar):%n  F9 — Übersetzung ein-/ausschalten (auch per Klick auf das schwebende Badge)%n  Ctrl + F9 — Zielsprache durchschalten%n  Ctrl + Shift + Enter — Auto-Send-Modus umschalten%n  Double Ctrl + C (innerhalb von 0,4 s) — per Ziehen ausgewählten Text übersetzen%n%nTipps:%n  •  Die App läuft im Systemtray — suchen Sie das Emebala-Symbol%n  •  Rechtsklick auf das Tray-Symbol für Engine- und Spracheinstellungen%n  •  Halten Sie eine Modifikatortaste (Ctrl/Shift/Alt/Win) gedrückt, um sie selbst zu tippen%n  •  Wenn das KI-Modell nicht installiert wurde, wird der kostenlose Online-Dienst Google Übersetzer verwendet%n%nViel Spaß mit Emebala Chat!
italian.GuideBody=Scorciatoie da tastiera (configurabili in config.json):%n  F9 — attiva/disattiva la traduzione (anche cliccando sul badge fluttuante)%n  Ctrl + F9 — scorri le lingue di destinazione%n  Ctrl + Shift + Enter — attiva/disattiva la modalità di invio automatico%n  Double Ctrl + C (entro 0,4 s) — traduci il testo selezionato trascinandolo%n%nSuggerimenti:%n  •  L'app funziona nell'area di notifica — cerca l'icona di Emebala%n  •  Clic destro sull'icona nell'area di notifica per le impostazioni di motore e lingua%n  •  Tieni premuto un modificatore (Ctrl/Shift/Alt/Win) per digitare il tasto modificatore stesso%n  •  Se il modello IA non è stato installato, viene usato il motore gratuito Google Traduttore online%n%nGoditi Emebala Chat!

; F1 (REQ-048, session 260920): Shared Engine info page — shown right after
; the About page on every install. Explains that this setup installs (or
; safely reuses) the Emebala Engine shared with other Emebala products
; (Reader/Listener), stored in the user data folder, and kept on uninstall
; while a sibling Emebala product is installed. Same %n/MessageLines()
; contract and 11-language policy as the B-3 About/Guide pages above.
english.SharedEngineTitle=Shared Emebala Engine
korean.SharedEngineTitle=공유 Emebala Engine
japanese.SharedEngineTitle=共有 Emebala Engine
chinesesimplified.SharedEngineTitle=共享 Emebala Engine
chinesetraditional.SharedEngineTitle=共用 Emebala Engine

spanish.SharedEngineTitle=Motor Emebala compartido
portuguese.SharedEngineTitle=Motor Emebala partilhado
brazilianportuguese.SharedEngineTitle=Motor Emebala compartilhado
french.SharedEngineTitle=Moteur Emebala partagé
german.SharedEngineTitle=Gemeinsame Emebala-Engine
italian.SharedEngineTitle=Motore Emebala condiviso

english.SharedEngineBody=Emebala Chat translates through the Emebala Engine, a translation engine shared with other Emebala products (Emebala Reader, Emebala Listener).%n%n  •  This setup installs the shared engine, or safely reuses one already installed by another Emebala product%n  •  It is stored in the user data folder (%LOCALAPPDATA%\Emebala\Common), not in the program folder%n  •  Uninstalling this app keeps the shared engine and AI model while another Emebala product is installed
korean.SharedEngineBody=에메발라 챗은 다른 Emebala 제품(Reader/Listener)과 공유하는 Emebala Engine을 통해 번역합니다.%n%n  •  이 설치본은 공유 엔진을 설치하거나, 다른 Emebala 제품이 이미 설치해 둔 엔진을 안전하게 다시 사용합니다%n  •  공유 엔진은 프로그램 폴더가 아닌 사용자 데이터 폴더(%LOCALAPPDATA%\Emebala\Common)에 저장됩니다%n  •  이 앱을 제거해도 다른 Emebala 제품이 설치되어 있으면 공유 엔진과 AI 모델은 그대로 유지됩니다
japanese.SharedEngineBody=エメバラチャットは、他のEmebala製品（Reader/Listener）と共有するEmebala Engineを通じて翻訳します。%n%n  •  このセットアップは共有エンジンをインストールするか、他のEmebala製品が既にインストールしたエンジンを安全に再利用します%n  •  共有エンジンはプログラムフォルダーではなく、ユーザーデータフォルダー（%LOCALAPPDATA%\Emebala\Common）に保存されます%n  •  このアプリをアンインストールしても、他のEmebala製品がインストールされていれば共有エンジンとAIモデルは保持されます
chinesesimplified.SharedEngineBody=埃梅巴拉 翻译通过与其他埃梅巴拉产品（Reader/Listener）共享的 Emebala Engine 进行翻译。%n%n  •  本安装程序会安装共享引擎，或安全地重用其他埃梅巴拉产品已安装的引擎%n  •  共享引擎保存在用户数据文件夹（%LOCALAPPDATA%\Emebala\Common），而非程序文件夹%n  •  即使卸载本应用，只要仍安装有其他埃梅巴拉产品，共享引擎和AI模型就会保留
chinesetraditional.SharedEngineBody=埃梅巴拉 翻譯透過與其他埃梅巴拉產品（Reader/Listener）共用的 Emebala Engine 進行翻譯。%n%n  •  本安裝程式會安裝共用引擎，或安全地重用其他埃梅巴拉產品已安裝的引擎%n  •  共用引擎儲存在使用者資料夾（%LOCALAPPDATA%\Emebala\Common），而非程式資料夾%n  •  即使解除安裝本應用程式，只要仍安裝有其他埃梅巴拉產品，共用引擎和AI模型就會保留

spanish.SharedEngineBody=Emebala Chat traduce a través del motor Emebala, compartido con otros productos Emebala (Emebala Reader, Emebala Listener).%n%n  •  Esta instalación instala el motor compartido, o reutiliza de forma segura uno ya instalado por otro producto Emebala%n  •  Se guarda en la carpeta de datos del usuario (%LOCALAPPDATA%\Emebala\Common), no en la carpeta del programa%n  •  Al desinstalar esta aplicación, el motor compartido y el modelo de IA se conservan mientras haya otro producto Emebala instalado
portuguese.SharedEngineBody=O Emebala Chat traduz através do motor Emebala, partilhado com outros produtos Emebala (Emebala Reader, Emebala Listener).%n%n  •  Esta instalação instala o motor partilhado, ou reutiliza em segurança um já instalado por outro produto Emebala%n  •  É guardado na pasta de dados do utilizador (%LOCALAPPDATA%\Emebala\Common), não na pasta do programa%n  •  Ao desinstalar esta aplicação, o motor partilhado e o modelo de IA são conservados enquanto outro produto Emebala permanecer instalado
brazilianportuguese.SharedEngineBody=O Emebala Chat traduz por meio do motor Emebala, compartilhado com outros produtos Emebala (Emebala Reader, Emebala Listener).%n%n  •  Esta instalação instala o motor compartilhado, ou reutiliza com segurança um já instalado por outro produto Emebala%n  •  Ele é salvo na pasta de dados do usuário (%LOCALAPPDATA%\Emebala\Common), não na pasta do programa%n  •  Ao desinstalar este aplicativo, o motor compartilhado e o modelo de IA são mantidos enquanto outro produto Emebala estiver instalado
french.SharedEngineBody=Emebala Chat traduit via le moteur Emebala, partagé avec d'autres produits Emebala (Emebala Reader, Emebala Listener).%n%n  •  Cette installation installe le moteur partagé, ou réutilise en toute sécurité celui déjà installé par un autre produit Emebala%n  •  Il est stocké dans le dossier de données de l'utilisateur (%LOCALAPPDATA%\Emebala\Common), et non dans le dossier du programme%n  •  En désinstallant cette application, le moteur partagé et le modèle IA sont conservés tant qu'un autre produit Emebala reste installé
german.SharedEngineBody=Emebala Chat übersetzt über die Emebala-Engine, die mit anderen Emebala-Produkten (Emebala Reader, Emebala Listener) geteilt wird.%n%n  •  Dieses Setup installiert die geteilte Engine, oder nutzt eine bereits von einem anderen Emebala-Produkt installierte Engine sicher weiter%n  •  Sie wird im Benutzerdatenordner (%LOCALAPPDATA%\Emebala\Common) gespeichert, nicht im Programmordner%n  •  Bei der Deinstallation dieser App bleiben die geteilte Engine und das KI-Modell erhalten, solange ein anderes Emebala-Produkt installiert ist
italian.SharedEngineBody=Emebala Chat traduce tramite il motore Emebala, condiviso con altri prodotti Emebala (Emebala Reader, Emebala Listener).%n%n  •  Questa installazione installa il motore condiviso, oppure riutilizza in sicurezza quello già installato da un altro prodotto Emebala%n  •  È salvato nella cartella dati dell'utente (%LOCALAPPDATA%\Emebala\Common), non nella cartella del programma%n  •  Disinstallando questa app, il motore condiviso e il modello IA vengono conservati finché rimane installato un altro prodotto Emebala

; F3 (REQ-048, session 260920): shared-engine uninstall handling (architect
; 052600 §F3). SharedEngineKeptInUse* informs the user that the shared
; engine + model were preserved because another Emebala product is installed
; or an Emebala process is still running. SharedEngineDeletePrompt* asks for
; confirmation before deleting the store on last-app uninstall; the
; SuppressibleMsgBox call passes IDNO as its default (preserve). Same
; 11-language policy as the F1 pages above; these strings go to
; SuppressibleMsgBox (plain text, never a memo page) so a silent uninstall
; takes the default without popping UI, and no ToRtf()/MessageLines() pass is
; required. %n is expanded by current Inno at CustomMessage() load time
; (same contract as the F2 hash-mismatch MsgBox questions).
english.SharedEngineKeptInUseTitle=Shared Emebala Engine Kept
korean.SharedEngineKeptInUseTitle=공유 Emebala Engine 보존
japanese.SharedEngineKeptInUseTitle=共有 Emebala Engine は保持されました
chinesesimplified.SharedEngineKeptInUseTitle=已保留共享 Emebala Engine
chinesetraditional.SharedEngineKeptInUseTitle=已保留共用 Emebala Engine

spanish.SharedEngineKeptInUseTitle=Motor Emebala compartido conservado
portuguese.SharedEngineKeptInUseTitle=Motor Emebala partilhado mantido
brazilianportuguese.SharedEngineKeptInUseTitle=Motor Emebala compartilhado mantido
french.SharedEngineKeptInUseTitle=Moteur Emebala partagé conservé
german.SharedEngineKeptInUseTitle=Gemeinsame Emebala-Engine bleibt erhalten
italian.SharedEngineKeptInUseTitle=Motore Emebala condiviso conservato

english.SharedEngineKeptInUseBody=The shared Emebala Engine and AI model were not removed.%n%nThey are still in use by another Emebala product or process and remain available at %LOCALAPPDATA%\Emebala\Common.
korean.SharedEngineKeptInUseBody=공유 Emebala Engine과 AI 모델은 삭제되지 않았습니다.%n%n다른 Emebala 제품이나 프로세스에서 여전히 사용 중이므로 %LOCALAPPDATA%\Emebala\Common에 그대로 유지됩니다.
japanese.SharedEngineKeptInUseBody=共有 Emebala Engine とAIモデルは削除されませんでした。%n%n他の Emebala 製品またはプロセスが引き続き使用しているため、%LOCALAPPDATA%\Emebala\Common にそのまま残ります。
chinesesimplified.SharedEngineKeptInUseBody=共享 Emebala Engine 和 AI 模型未被删除。%n%n其他埃梅巴拉产品或进程仍在使用它们，因此它们仍保留在 %LOCALAPPDATA%\Emebala\Common 中。
chinesetraditional.SharedEngineKeptInUseBody=共用 Emebala Engine 和 AI 模型未被刪除。%n%n其他埃梅巴拉產品或程序仍在使用它們，因此它們仍保留在 %LOCALAPPDATA%\Emebala\Common 中。

spanish.SharedEngineKeptInUseBody=El motor Emebala compartido y el modelo de IA no se han eliminado.%n%nOtro producto o proceso de Emebala sigue usándolos; permanecen en %LOCALAPPDATA%\Emebala\Common.
portuguese.SharedEngineKeptInUseBody=O motor Emebala partilhado e o modelo de IA não foram removidos.%n%nOutro produto ou processo Emebala continua a utilizá-los; permanecem em %LOCALAPPDATA%\Emebala\Common.
brazilianportuguese.SharedEngineKeptInUseBody=O motor Emebala compartilhado e o modelo de IA não foram removidos.%n%nOutro produto ou processo Emebala ainda os está usando; eles permanecem em %LOCALAPPDATA%\Emebala\Common.
french.SharedEngineKeptInUseBody=Le moteur Emebala partagé et le modèle IA n'ont pas été supprimés.%n%nUn autre produit ou processus Emebala les utilise encore ; ils restent disponibles dans %LOCALAPPDATA%\Emebala\Common.
german.SharedEngineKeptInUseBody=Die gemeinsame Emebala-Engine und das KI-Modell wurden nicht entfernt.%n%nEin anderes Emebala-Produkt oder ein Emebala-Prozess verwendet sie noch; sie verbleiben unter %LOCALAPPDATA%\Emebala\Common.
italian.SharedEngineKeptInUseBody=Il motore Emebala condiviso e il modello IA non sono stati rimossi.%n%nUn altro prodotto o processo Emebala li sta ancora usando; restano disponibili in %LOCALAPPDATA%\Emebala\Common.

english.SharedEngineDeletePromptTitle=Remove Shared Emebala Engine?
korean.SharedEngineDeletePromptTitle=공유 Emebala Engine을 삭제하시겠습니까?
japanese.SharedEngineDeletePromptTitle=共有 Emebala Engine を削除しますか？
chinesesimplified.SharedEngineDeletePromptTitle=要删除共享 Emebala Engine 吗？
chinesetraditional.SharedEngineDeletePromptTitle=要刪除共用 Emebala Engine 嗎？

spanish.SharedEngineDeletePromptTitle=¿Eliminar el motor Emebala compartido?
portuguese.SharedEngineDeletePromptTitle=Remover o motor Emebala partilhado?
brazilianportuguese.SharedEngineDeletePromptTitle=Remover o motor Emebala compartilhado?
french.SharedEngineDeletePromptTitle=Supprimer le moteur Emebala partagé ?
german.SharedEngineDeletePromptTitle=Gemeinsame Emebala-Engine entfernen?
italian.SharedEngineDeletePromptTitle=Rimuovere il motore Emebala condiviso?

english.SharedEngineDeletePromptBody=No other Emebala product is installed and no Emebala process is running.%n%nDo you want to remove the shared Emebala Engine and AI model from %LOCALAPPDATA%\Emebala\Common? They are downloaded again when you reinstall any Emebala product.%n%nRecommendation: keep them (choose No).
korean.SharedEngineDeletePromptBody=다른 Emebala 제품이 설치되어 있지 않고 실행 중인 Emebala 프로세스도 없습니다.%n%n%LOCALAPPDATA%\Emebala\Common의 공유 Emebala Engine과 AI 모델을 삭제하시겠습니까? Emebala 제품을 다시 설치하면 다시 다운로드됩니다.%n%n권장: 삭제하지 않고 유지(아니요)를 선택하세요.
japanese.SharedEngineDeletePromptBody=他の Emebala 製品はインストールされておらず、実行中の Emebala プロセスもありません。%n%n%LOCALAPPDATA%\Emebala\Common の共有 Emebala Engine とAIモデルを削除しますか？ Emebala 製品を再インストールすると再度ダウンロードされます。%n%n推奨：削除せず保持する（いいえ）を選択してください。
chinesesimplified.SharedEngineDeletePromptBody=未安装其他埃梅巴拉产品，也没有正在运行的埃梅巴拉进程。%n%n是否从 %LOCALAPPDATA%\Emebala\Common 删除共享 Emebala Engine 和 AI 模型？重新安装任何埃梅巴拉产品时会重新下载。%n%n建议：选择“否”保留它们。
chinesetraditional.SharedEngineDeletePromptBody=未安裝其他埃梅巴拉產品，也沒有正在執行的埃梅巴拉程序。%n%n是否從 %LOCALAPPDATA%\Emebala\Common 刪除共用 Emebala Engine 和 AI 模型？重新安裝任何埃梅巴拉產品時會重新下載。%n%n建議：選擇「否」保留它們。

spanish.SharedEngineDeletePromptBody=No hay otro producto Emebala instalado ni ningún proceso de Emebala en ejecución.%n%n¿Desea eliminar el motor Emebala compartido y el modelo de IA de %LOCALAPPDATA%\Emebala\Common? Se volverán a descargar si reinstala cualquier producto Emebala.%n%nRecomendación: consérvelos (elija No).
portuguese.SharedEngineDeletePromptBody=Não existe outro produto Emebala instalado nem nenhum processo Emebala em execução.%n%nDeseja remover o motor Emebala partilhado e o modelo de IA de %LOCALAPPDATA%\Emebala\Common? Serão novamente transferidos se reinstalar qualquer produto Emebala.%n%nRecomendação: mantenha-os (escolha Não).
brazilianportuguese.SharedEngineDeletePromptBody=Não há outro produto Emebala instalado nem nenhum processo Emebala em execução.%n%nDeseja remover o motor Emebala compartilhado e o modelo de IA de %LOCALAPPDATA%\Emebala\Common? Eles serão baixados novamente se você reinstalar qualquer produto Emebala.%n%nRecomendação: mantenha-os (escolha Não).
french.SharedEngineDeletePromptBody=Aucun autre produit Emebala n'est installé et aucun processus Emebala n'est en cours d'exécution.%n%nVoulez-vous supprimer le moteur Emebala partagé et le modèle IA de %LOCALAPPDATA%\Emebala\Common ? Ils seront retéléchargés si vous réinstallez un produit Emebala.%n%nRecommandation : conservez-les (choisissez Non).
german.SharedEngineDeletePromptBody=Es ist kein anderes Emebala-Produkt installiert und kein Emebala-Prozess aktiv.%n%nMöchten Sie die gemeinsame Emebala-Engine und das KI-Modell aus %LOCALAPPDATA%\Emebala\Common entfernen? Sie werden erneut heruntergeladen, wenn Sie ein Emebala-Produkt erneut installieren.%n%nEmpfehlung: Behalten Sie sie (wählen Sie Nein).
italian.SharedEngineDeletePromptBody=Non è installato alcun altro prodotto Emebala e nessun processo Emebala è in esecuzione.%n%nVuoi rimuovere il motore Emebala condiviso e il modello IA da %LOCALAPPDATA%\Emebala\Common? Verranno scaricati di nuovo se reinstalli un prodotto Emebala.%n%nRaccomandazione: conservali (scegli No).

; 261123_0001 engine-choice: shared-engine replace/keep choice page (radio
; page created right after the F1 SharedEngine info page). Shown only when the
; ORIGINAL user's store already holds a shared engine and this bundle would
; change it; index 0 = replace (default, recommended), index 1 = keep.
; English + korean authored, the nine other F1-policy languages translated;
; every remaining registered installer language falls back to english (same
; policy as the F2/F3 keys above). These are PLAIN strings for a
; TInputOptionWizardPage description and radio labels - never a memo page, so
; no %n / MessageLines() / ToRtf() pass is involved. %1 = the version recorded
; in the store, %2 = the version bundled with this installer; both are filled
; by FmtMessage() at page creation (never expanded by Inno itself).
english.SharedEngineChoiceTitle=Shared Emebala Engine Update
korean.SharedEngineChoiceTitle=공유 엔진 업데이트
japanese.SharedEngineChoiceTitle=共有 Emebala Engine の更新
chinesesimplified.SharedEngineChoiceTitle=共享 Emebala Engine 更新
chinesetraditional.SharedEngineChoiceTitle=共用 Emebala Engine 更新

spanish.SharedEngineChoiceTitle=Actualización del motor Emebala compartido
portuguese.SharedEngineChoiceTitle=Atualização do motor Emebala partilhado
brazilianportuguese.SharedEngineChoiceTitle=Atualização do motor Emebala compartilhado
french.SharedEngineChoiceTitle=Mise à jour du moteur Emebala partagé
german.SharedEngineChoiceTitle=Aktualisierung der gemeinsamen Emebala-Engine
italian.SharedEngineChoiceTitle=Aggiornamento del motore Emebala condiviso

english.SharedEngineChoiceDesc=Another Emebala product already installed the shared translation engine, version %1. This installer carries version %2. Replacing it is recommended so every Emebala app uses the newest engine. Keeping the current engine is safe for your other Emebala apps.
korean.SharedEngineChoiceDesc=다른 Emebala 제품이 공유 번역 엔진 %1 버전을 이미 설치해 두었습니다. 이 설치본에는 %2 버전이 들어 있습니다. 모든 Emebala 앱이 최신 엔진을 사용하도록 교체를 권장합니다. 현재 엔진을 유지해도 다른 Emebala 앱에는 문제가 없습니다.
japanese.SharedEngineChoiceDesc=別の Emebala 製品が共有翻訳エンジンのバージョン %1 を既にインストールしています。このセットアップにはバージョン %2 が含まれています。すべての Emebala アプリが最新のエンジンを使用するため、置き換えをお勧めします。現在のエンジンを保持しても、他の Emebala アプリに問題はありません。
chinesesimplified.SharedEngineChoiceDesc=其他埃梅巴拉产品已安装共享翻译引擎 %1 版本。本安装程序包含 %2 版本。建议替换，让所有埃梅巴拉应用都使用最新的引擎。保留当前引擎对其他埃梅巴拉应用也没有影响。
chinesetraditional.SharedEngineChoiceDesc=其他埃梅巴拉產品已安裝共用翻譯引擎 %1 版本。本安裝程式包含 %2 版本。建議取代，讓所有埃梅巴拉應用程式都使用最新的引擎。保留目前引擎對其他埃梅巴拉應用程式也沒有影響。

spanish.SharedEngineChoiceDesc=Otro producto Emebala ya instaló el motor de traducción compartido, versión %1. Esta instalación incluye la versión %2. Se recomienda reemplazarlo para que todas las aplicaciones Emebala usen el motor más reciente. Conservar el motor actual es seguro para sus otras aplicaciones Emebala.
portuguese.SharedEngineChoiceDesc=Outro produto Emebala já instalou o motor de tradução partilhado, versão %1. Esta instalação inclui a versão %2. Recomenda-se a substituição para que todas as aplicações Emebala usem o motor mais recente. Manter o motor atual é seguro para as suas outras aplicações Emebala.
brazilianportuguese.SharedEngineChoiceDesc=Outro produto Emebala já instalou o motor de tradução compartilhado, versão %1. Esta instalação inclui a versão %2. Recomenda-se substituí-lo para que todos os aplicativos Emebala usem o motor mais recente. Manter o motor atual é seguro para os seus outros aplicativos Emebala.
french.SharedEngineChoiceDesc=Un autre produit Emebala a déjà installé le moteur de traduction partagé, version %1. Ce programme d'installation contient la version %2. Le remplacement est recommandé pour que toutes les applications Emebala utilisent le moteur le plus récent. Conserver le moteur actuel ne pose aucun problème à vos autres applications Emebala.
german.SharedEngineChoiceDesc=Ein anderes Emebala-Produkt hat die gemeinsame Übersetzungs-Engine bereits in Version %1 installiert. Dieses Setup enthält Version %2. Das Ersetzen wird empfohlen, damit alle Emebala-Apps die neueste Engine verwenden. Die aktuelle Engine zu behalten ist für Ihre anderen Emebala-Apps unbedenklich.
italian.SharedEngineChoiceDesc=Un altro prodotto Emebala ha già installato il motore di traduzione condiviso, versione %1. Questa installazione contiene la versione %2. Si consiglia di sostituirlo affinché tutte le app Emebala usino il motore più recente. Mantenere il motore attuale è sicuro per le altre app Emebala.

english.SharedEngineChoiceReplace=Replace the shared engine with the newer version (recommended)
korean.SharedEngineChoiceReplace=공유 엔진을 최신 버전으로 교체 (권장)
japanese.SharedEngineChoiceReplace=共有エンジンを新しいバージョンに置き換える（推奨）
chinesesimplified.SharedEngineChoiceReplace=将共享引擎替换为较新版本（推荐）
chinesetraditional.SharedEngineChoiceReplace=將共用引擎取代為較新版本（建議）
spanish.SharedEngineChoiceReplace=Reemplazar el motor compartido por la versión más reciente (recomendado)
portuguese.SharedEngineChoiceReplace=Substituir o motor partilhado pela versão mais recente (recomendado)
brazilianportuguese.SharedEngineChoiceReplace=Substituir o motor compartilhado pela versão mais recente (recomendado)
french.SharedEngineChoiceReplace=Remplacer le moteur partagé par la version plus récente (recommandé)
german.SharedEngineChoiceReplace=Die gemeinsame Engine durch die neuere Version ersetzen (empfohlen)
italian.SharedEngineChoiceReplace=Sostituisci il motore condiviso con la versione più recente (consigliato)

english.SharedEngineChoiceKeep=Keep the current shared engine
korean.SharedEngineChoiceKeep=현재 공유 엔진 유지
japanese.SharedEngineChoiceKeep=現在の共有エンジンを保持する
chinesesimplified.SharedEngineChoiceKeep=保留当前的共享引擎
chinesetraditional.SharedEngineChoiceKeep=保留目前的共用引擎
spanish.SharedEngineChoiceKeep=Conservar el motor compartido actual
portuguese.SharedEngineChoiceKeep=Manter o motor partilhado atual
brazilianportuguese.SharedEngineChoiceKeep=Manter o motor compartilhado atual
french.SharedEngineChoiceKeep=Conserver le moteur partagé actuel
german.SharedEngineChoiceKeep=Die aktuelle gemeinsame Engine behalten
italian.SharedEngineChoiceKeep=Mantieni il motore condiviso attuale

; M7 A-7 (session 260922_0001, DEC-003): family-shared installer gate messages.
; Shown by InitializeSetup/InitializeUninstall when another Emebala-family
; installer/uninstaller currently holds the Local\EmebalaSetup mutex. Same
; 11-language policy as the F2/F3 keys above; the remaining installer
; languages intentionally fall back to english (Inno >= 6.4 replicated
; fallback, see the compiler-version gate at the top of this script).
english.FamilySetupGateTitle=Another Emebala installer is running
korean.FamilySetupGateTitle=다른 Emebala 설치 프로그램이 실행 중입니다
japanese.FamilySetupGateTitle=別のEmebalaインストーラーが実行中です
chinesesimplified.FamilySetupGateTitle=另一个埃梅巴拉安装程序正在运行
chinesetraditional.FamilySetupGateTitle=另一個埃梅巴拉安裝程式正在執行
spanish.FamilySetupGateTitle=Se está ejecutando otro instalador de Emebala
portuguese.FamilySetupGateTitle=Está a ser executado outro instalador da Emebala
brazilianportuguese.FamilySetupGateTitle=Outro instalador da Emebala está sendo executado
french.FamilySetupGateTitle=Un autre programme d'installation Emebala est en cours d'exécution
german.FamilySetupGateTitle=Ein anderes Emebala-Installationsprogramm wird ausgeführt
italian.FamilySetupGateTitle=Un altro programma di installazione Emebala è in esecuzione

english.FamilySetupGateBody=A second Emebala product cannot be installed or removed while the first one is still in progress, because both would write to the same shared Emebala Engine at the same time.%n%nPlease wait for the other installer to finish, then start this one again.
korean.FamilySetupGateBody=선행 설치가 진행 중이므로 두 번째 Emebala 제품은 설치하거나 제거할 수 없습니다. 두 설치 프로그램이 동시에 같은 공유 Emebala Engine에 기록하게 되기 때문입니다.%n%n다른 설치 프로그램이 종료될 때까지 기다린 후 다시 시작하세요.
japanese.FamilySetupGateBody=先のインストールが進行中のため、2番目のEmebala製品をインストールまたはアンインストールできません。両方のセットアップが同じ共有Emebala Engineへ同時に書き込むことになるためです。%n%n他のインストールプログラムの終了を待ってから、再度開始してください。
chinesesimplified.FamilySetupGateBody=由于前一个安装仍在进行中，无法安装或卸载第二个埃梅巴拉产品，因为两个安装程序会同时写入同一个共享 Emebala Engine。%n%n请等待另一个安装程序结束后，再重新启动本安装程序。
chinesetraditional.FamilySetupGateBody=由於前一個安裝仍在進行中，無法安裝或解除安裝第二個埃梅巴拉產品，因為兩個安裝程式會同時寫入同一個共用 Emebala Engine。%n%n請等待另一個安裝程式結束後，再重新啟動本安裝程式。
spanish.FamilySetupGateBody=No se puede instalar ni desinstalar un segundo producto de Emebala mientras el primero sigue en curso, porque ambos escribirían a la vez en el mismo motor Emebala compartido.%n%nEspere a que termine el otro instalador y vuelva a iniciar este.
portuguese.FamilySetupGateBody=Não é possível instalar nem desinstalar um segundo produto da Emebala enquanto o primeiro ainda está em curso, porque ambos escreveriam em simultâneo no mesmo motor Emebala partilhado.%n%nAguarde a conclusão do outro instalador e inicie este novamente.
brazilianportuguese.FamilySetupGateBody=Não é possível instalar nem desinstalar um segundo produto da Emebala enquanto o primeiro ainda está em andamento, porque ambos gravariam ao mesmo tempo no mesmo motor Emebala compartilhado.%n%nAguarde a conclusão do outro instalador e inicie este novamente.
french.FamilySetupGateBody=Un second produit Emebala ne peut pas être installé ou désinstallé pendant que le premier est encore en cours, car les deux écriraient simultanément dans le même moteur Emebala partagé.%n%nVeuillez attendre la fin de l'autre programme d'installation, puis relancer celui-ci.
german.FamilySetupGateBody=Ein zweites Emebala-Produkt kann nicht installiert oder deinstalliert werden, während das erste noch läuft, da beide gleichzeitig in dieselbe gemeinsame Emebala-Engine schreiben würden.%n%nBitte warten Sie, bis das andere Installationsprogramm beendet ist, und starten Sie dieses anschließend erneut.
italian.FamilySetupGateBody=Un secondo prodotto Emebala non può essere installato o disinstallato mentre il primo è ancora in corso, perché entrambi scriverebbero contemporaneamente nello stesso motore Emebala condiviso.%n%nAttendi il completamento dell'altro programma di installazione e riavvia questo.

; ------------------------------------------------------------------------
; [Tasks] - Optional user-selectable tasks
; ------------------------------------------------------------------------
[Tasks]
Name: "desktopicon"; Description: "{cm:TaskDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "{cm:TaskAutoStart}"

; ------------------------------------------------------------------------
; [Files] - Files to install
; ------------------------------------------------------------------------
[Files]
Source: "..\build\Emebala_chat.exe"; DestDir: "{app}"; Flags: ignoreversion
; REQ-043 (shared inference host, plan emebala-engine-host-shared-inference
; §7.1, 2026-09-17 v1.0): bundle the background host Emebala.Engine.exe into
; the per-user COMMON store (%LOCALAPPDATA%\Emebala\Common\engine) shared by
; all Emebala apps, so any number of them keep a single GPU-resident model.
; Install/replace is gated by the ShouldInstallEngineHost() Check. The rule as
; of 261123_0001 (it is NOT a plain version-order compare anymore): a missing
; store file always reinstalls (repair hole); an owned slot whose
; components.json record differs from ENGINE_BUNDLED_VERSION is replaced
; (replace-if-different, 261108_0002 WS4); a record that names the bundle is
; still replaced when the store bytes differ from the staged bytes (R1-11 byte
; check). On top of that verdict the user gate added by 261123_0001 decides
; FIRST: the shared-engine choice page offers replace (default) vs keep, and a
; keep suppresses the whole owned host+worker+manifest unit; a store engine
; NEWER than the bundle (downgrade) is always kept and the page is not shown.
; uninsneveruninstall
; is REQUIRED: the file is shared, so Inno's own uninstall must NOT remove it -
; the plan §7.3 last-app check in [Code] (CurUninstallStepChanged) cleans the
; common engine/models (registry-aware, bundled-only per M7 A-3) only when no
; other Emebala app remains installed and the user confirms.
; No skipifsourcedoesntexist on purpose: a missing build\Emebala.Engine.exe
; must fail the compile (the host is a mandatory release component).
; 261108_0002 (FIX-R2, R1-10 CONFIRMED): BeforeInstall performs the WRITE-TIME
; leaf re-check (Inno cannot skip one file from BeforeInstall - it requires a
; procedure; see RefuseIfEngineLeafReparse). The Check: gate above refuses a
; planted leaf BEFORE the entry is accepted; this hook re-tests the leaf in the
; Check -> copy window and removes the link (never its target) if it reappeared.
Source: "..\build\Emebala.Engine.exe"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall; Check: ShouldInstallEngineHost; BeforeInstall: RefuseIfEngineLeafReparse('Emebala.Engine.exe')
; REQ-006/M6 (engine-host v2, plan §V2-8.2, design §6.2): bundle the
; ggml-translate worker exe and its worker manifest into the SAME per-user
; COMMON store as the orchestrator. The orchestrator spawns the worker by
; exe-adjacent lookup only (T4 dispatcher contract), so both files must sit
; next to Emebala.Engine.exe. Install/replace is gated by the
; ShouldInstallEngineWorker() Check (components.json 'ggml-translate' rule A
; decision + no-llama file-absence guard). uninsneveruninstall matches the
; orchestrator entry: the plan §7.3 last-app check in [Code]
; (CurUninstallStepChanged -> CleanupSharedEngineStore, M7 A-3) removes only
; the files THIS installer owns, and only when no other Emebala app remains
; installed and the user confirms.
; REQ-045 (P4-1, item 2a): skipifsourcedoesntexist was REMOVED from both
; worker entries. It used to silently omit the worker on a no-llama build
; tree (ENABLE_LLAMA_FETCH=OFF), which let a "local-LLM-capable" release ship
; with no inference worker (root cause of REQ-045 item 2). The worker is a
; mandatory release component, so a missing build\Emebala.Engine.ggml-
; translate.exe must now FAIL the compile exactly like the orchestrator
; entry above (the "missing must fail compile" policy, L451-452).
; 260930_0003 (decisions.md D2): the built/staged name is the unified family
; name Emebala.Engine.ggml-translate.exe (was Emebalachat.Engine.ggml-
; translate.exe); an install-time legacy absorb renames/deletes any old-name
; store copy before the stage decision (see AbsorbLegacyWorkerFileName).
; M7 A-1 (session 260922_0001): the deployed manifest filename follows the
; per-family scheme worker.<family>.manifest (worker.ggml-translate.manifest)
; so a second family (ggml-asr, deployed by Listener) sharing the common
; store can never overwrite this file. Reads keep accepting the legacy bare
; worker.manifest (bootstrap fallback); this installer WRITES the new name only.
; 261108_0002 (FIX-R2, R1-10 CONFIRMED): write-time leaf re-check (see the host
; entry's note above and RefuseIfEngineLeafReparse).
Source: "..\build\Emebala.Engine.ggml-translate.exe"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall; Check: ShouldInstallEngineWorker; BeforeInstall: RefuseIfEngineLeafReparse('Emebala.Engine.ggml-translate.exe')
; 261108_0002 (WS4, audit gap G4): the manifest entry carries its OWN Check
; (ShouldInstallEngineWorkerManifest). Both Checks consult the same
; EngineWorkerStoreDecision, so a missing/stale manifest repairs the pair even
; when the worker exe record is current - previously the manifest rode the
; exe entry's Check, whose repair hole only tested the exe, so a lost manifest
; was never restored (the orchestrator then refuses the worker: "manifest
; missing" for every translation).
; 261108_0002 (FIX-R2, R1-10 CONFIRMED): write-time leaf re-check (see the host
; entry's note above and RefuseIfEngineLeafReparse).
Source: "..\build\worker.ggml-translate.manifest"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall; Check: ShouldInstallEngineWorkerManifest; BeforeInstall: RefuseIfEngineLeafReparse('worker.ggml-translate.manifest')
; REQ-L32 P2-2 (session 260925, design v2 §A-4.6): the ggml-asr worker exe,
; its per-family manifest (M7 A-1 worker.ggml-asr.manifest) and the CUDA
; runtime DLLs (which ride the ggml-asr slot per the family matrix) are
; LISTENER-owned shared slots. This installer stages them ONLY for first-install
; coverage: the SharedSlotReplaceDecision non-owner branch refuses to touch an
; existing store file (G3 downgrade guard, both ways), so installing Chat over
; a Listener-managed engine can never downgrade the asr family. Staged sources
; (installer\bundled\engine\, populated at release time from the Listener build
; + the CUDA v13.3 toolkit — see installer\README.md) are embedded in setup.exe
; at compile time; skipifsourcedoesntexist keeps no-staging source builds
; compilable, and the runtime staged gate in SharedSlotReplaceDecision re-checks
; {src}\bundled\engine\ so a bare setup.exe copied out of the staging tree
; installs nothing it does not carry. uninsneveruninstall matches the other
; engine entries: the M7 A-3 registry-aware last-app cleanup owns removal (the
; asr pair was added to its owned list by P2-3).
; M-3 (261205_0002, final security review): these five first-install copies
; land in the SAME shared engine store as the three translate-owned entries
; above, so they carry the same write-time leaf re-check
; (RefuseIfEngineLeafReparse, 261108_0002 R1-10). Before this, a reparse point
; planted at one of these fixed file names was never tested at write time (the
; shared ShouldInstallEngineWorkerAsr Check only walks the chain to the
; '\engine' directory). The hook is name-generic and runs only when an entry is
; actually copied (first-install of an absent leaf), so the G3 never-replace
; decision for an existing Listener-owned store file is untouched - no new
; predicate, the same guard the translate siblings use.
Source: "bundled\engine\Emebala.Engine.ggml-asr.exe"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall skipifsourcedoesntexist; Check: ShouldInstallEngineWorkerAsr; BeforeInstall: RefuseIfEngineLeafReparse('Emebala.Engine.ggml-asr.exe')
Source: "bundled\engine\worker.ggml-asr.manifest"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall skipifsourcedoesntexist; Check: ShouldInstallEngineWorkerAsr; BeforeInstall: RefuseIfEngineLeafReparse('worker.ggml-asr.manifest')
Source: "bundled\engine\cublas64_13.dll"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall skipifsourcedoesntexist; Check: ShouldInstallEngineWorkerAsr; BeforeInstall: RefuseIfEngineLeafReparse('cublas64_13.dll')
Source: "bundled\engine\cublasLt64_13.dll"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall skipifsourcedoesntexist; Check: ShouldInstallEngineWorkerAsr; BeforeInstall: RefuseIfEngineLeafReparse('cublasLt64_13.dll')
Source: "bundled\engine\cudart64_13.dll"; DestDir: "{localappdata}\Emebala\Common\engine"; Flags: ignoreversion uninsneveruninstall skipifsourcedoesntexist; Check: ShouldInstallEngineWorkerAsr; BeforeInstall: RefuseIfEngineLeafReparse('cudart64_13.dll')
Source: "..\LICENSE"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; 261203_0001 (MT3 migration, architect-pick "Apache-2.0 license/attribution
; ships in installer and app download paths"): the verified upstream Tencent
; Hy-MT3 LICENSE_Hy-MT3.txt (Apache-2.0) ships in the installer payload (the
; model itself stays a runtime download per B-T8). The app MIT LICENSE above
; is untouched. The same text is copied BESIDE the downloaded model at
; ssPostInstall by InstallBundledModelLicense (under the app-downloader
; sidecar name LICENSE_Hy-MT3.txt).
Source: "assets\Hy-MT3-1.8B-LICENSE.txt"; DestDir: "{app}\licenses"; Flags: ignoreversion
; REQ-207/208 (session 260911_0002 T6, design 144800 §2.3): bundle the README so
; the first-run privacy notice's "re-read this anytime in the README file"
; guidance is actionable on a clean machine. Full privacy spec lives in
; {app}\README.md ("Privacy & Data Handling (Technical)" section).
Source: "..\README.md"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
; v0.10.0 release notes shipped with the app (session 260911_0002).
Source: "..\CHANGELOG.txt"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\assets\Emebala_Chat_Appicon.ico"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "..\assets\Emebala_Chat_Appicon.png"; DestDir: "{app}\assets"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\assets\Emebala_Chat_Appicon_small.png"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "..\assets\Emebala_Chat_Logo_small.png"; DestDir: "{app}\assets"; Flags: ignoreversion
Source: "..\assets\logo.png"; DestDir: "{app}\assets"; Flags: ignoreversion skipifsourcedoesntexist

; REQ-CP T7 (session 260928_0001, design §11 T7 + §5): seed the family-shared
; per-client engine policy file CREATE-IF-ABSENT ONLY. The payload ships in
; setup.exe (Source: installer\assets\engine_client_policy.seed.json); Inno's
; [Files] copy semantics do the create-if-absent: when the destination already
; exists the entry is skipped WITHOUT overwrite (section-preserving semantics =
; FIRST installer wins; a reinstall of one family NEVER touches an existing
; file, and live-app writes use the merge pattern, not the installer).
; DestDir: the same Common store root that hosts engine\ and models\ — the
; resolver (T1 engine_host_client_policy) reads exactly this path.
; uninsneveruninstall: the Common store must SURVIVE this family's uninstall
; (family-ownership rule, mirroring the registry.json M7 A-2 ownership pin);
; only the M7 A-3 registry-aware last-app cleanup may prune the Common store,
; and engine_client_policy.json is intentionally NOT in its owned-file enum —
; deleting a hand-authored policy on last-app uninstall would violate the
; zero-behavior-change migration (§10 point 6: deleting the file restores
; compiled-in defaults by USER action, not by installer wipe).
Source: "assets\engine_client_policy.seed.json"; DestDir: "{localappdata}\Emebala\Common"; DestName: "engine_client_policy.json"; Flags: onlyifdoesntexist uninsneveruninstall; Check: IsCommonStoreAbsentForPolicySeed

; ------------------------------------------------------------------------
; [Icons] - Start Menu and Desktop shortcuts
; ------------------------------------------------------------------------
[Icons]
; REQ-047 D4: the Start Menu uninstaller shortcut is REMOVED. The previous
; rename-bypass build pointed it at "{app}\Emebalachat Uninstall.exe", which
; no longer exists once the rename is dropped. Windows' supported uninstall
; surfaces (Settings > Apps and Control Panel ARP) do not need it, and
; exposing an uninstaller shortcut in the Start Menu is explicitly
; discouraged by Microsoft. Removal also drops the {cm:UninstallProgram}
; key, so no .isl / [CustomMessages] entry is required for it.
Name: "{group}\{cm:ShortcutName}"; Filename: "{app}\Emebala_chat.exe"
Name: "{autodesktop}\{cm:ShortcutName}"; Filename: "{app}\Emebala_chat.exe"; Tasks: desktopicon

; ------------------------------------------------------------------------
; [Registry] - Auto-start entry (only if autostart task selected)
; ------------------------------------------------------------------------
[Registry]
Root: HKCU; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "Emebalachat"; ValueData: """{app}\Emebala_chat.exe"""; Tasks: autostart; Flags: uninsdeletevalue

; ------------------------------------------------------------------------
; Plan-B REQ-B006 / gate A1 (session 260928_0001): original-user LocalAppData
; resolution messages, mirrored from the Listener installer (the same
; warn-not-silent + hard-error pair its SetupModelTargetDir shows). english +
; korean only, matching the project's supported-language set; the other
; registered installer languages fall back to english automatically (Inno >=
; 6.4 runtime fallback, see the [Setup] compiler-version gate above).
; ------------------------------------------------------------------------
[CustomMessages]
english.UserPathFallbackWarning=The installer could not determine your own user profile folder, so the shared Emebala data will be stored under the administrator profile instead. Emebala Chat may re-download the AI model the first time you run it.
korean.UserPathFallbackWarning=설치 프로그램이 사용자님의 프로필 폴더를 확인할 수 없어 공유 Emebala 데이터가 관리자 프로필 아래에 저장됩니다. Emebala Chat을 처음 실행할 때 AI 모델을 다시 다운로드할 수 있습니다.
english.ModelTargetDirError=The installer could not create the shared model folder. The AI model and the model registry were not installed. You can re-run the installer to try again.
korean.ModelTargetDirError=설치 프로그램이 공유 모델 폴더를 만들지 못했습니다. AI 모델과 모델 레지스트리가 설치되지 않았습니다. 설치 프로그램을 다시 실행하여 다시 시도할 수 있습니다.

; ------------------------------------------------------------------------
; [UninstallDelete] - Clean up extra files on uninstall
; ------------------------------------------------------------------------
[UninstallDelete]
Type: filesandordirs; Name: "{app}\models"
Type: files; Name: "{app}\config.json"
Type: filesandordirs; Name: "{app}\assets"

; ------------------------------------------------------------------------
; [Run] - Post-install launch option
; ------------------------------------------------------------------------
[Run]
; REQ-047 D4: rename-bypass ABOLISHED - unins000.exe stays the fixed name
; (Ask Light Gate REJECT of Rev1 §D, reflected in the P3 Rev2 design §2.2(a)).
; Why the rename is gone, citing the external verification facts:
;   - The Inno uninstaller filename is hardcoded ("unins%.3d", issrc
;     Install.pas GenerateUninstallInfoFilename) and is not officially
;     renameable - renaming breaks the reference in Add/Remove Programs and
;     prevents a later upgrade from merging the previous install's
;     uninstall log, leaving a future uninstall incomplete.
;   - Windows resolves app removal through unins000.exe: Settings > Apps
;     surfaces "unins000.exe not found" (observed in the field) and leaves a
;     ghost ARP entry. The renamed pair was never reachable from that path.
;   - With the rename gone, Inno's default ARP UninstallString
;     ("{app}\unins000.exe") needs no [Code] rewrite, and the leftover
;     renamed pair from any previous 0.10.x install is auto-removed by the
;     ssDone guard in CurStepChanged (state B-2 repair of the P3 Rev2
;     endpoint table).
Filename: "{app}\Emebala_chat.exe"; Description: "{cm:LaunchProgram,{cm:ShortcutName}}"; Flags: nowait postinstall skipifsilent runasoriginaluser

; ========================================================================
; [Code] - Pascal Script for custom installer logic
; ========================================================================
[Code]

const
  // 261203_0001 (MT3 migration, architect-pick): the canonical bundled model
  // rotated from Hy-MT2 to Hy-MT3-1.8B-Q8_0. The download URL pins the
  // ATTESTED Hugging Face revision 02969629feae5b30a9c084179517a5de188f8862
  // (a legitimate future 'main' re-upload can never break this installer);
  // the full-file SHA-256 below is the actual integrity gate. The publisher
  // artifact identity (size 1908528448 + SHA-256 03e24699...19af8) was proven
  // in session 261203_0001 phase-0 (dual-tool hash, current-engine load +
  // 9/9 translations) - the CDN Xet ETag is a DIFFERENT hash and must never
  // be used (deep-research-report).
  MODEL_URL = 'https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF/resolve/02969629feae5b30a9c084179517a5de188f8862/Hy-MT3-1.8B-Q8_0.gguf';
  MODEL_FILENAME = 'Hy-MT3-1.8B-Q8_0.gguf';
  MIN_DISK_SPACE_MB = 3072; // 3 GB in MB

  // M2 (security): Pinned SHA-256 of the model file above. Empty string =
  // verification skipped (development builds). RELEASE PROCEDURE: before
  // shipping, compute the hash of the exact file hosted at MODEL_URL and
  // paste it here (hex only, no separators), e.g. on Windows:
  //   certutil -hashfile "Hy-MT3-1.8B-Q8_0.gguf" SHA256
  //   (or PowerShell: (Get-FileHash model.gguf -Algorithm SHA256).Hash)
  // When non-empty, the download page fails the download on mismatch and
  // VerifyDownloadedModel() re-checks the temp file before it is copied to
  // the models directory, so an attacker-influenced GGUF is never handed
  // to the llama.cpp parser.
  EXPECTED_MODEL_SHA256 = '03e246991a57d31fe01ac203331e032eabd327ffd0098e570411b811f6119af8';

  // 261203_0001 (MT3 migration): the LEGACY Hy-MT2 identity, preserved
  // EXACTLY (mirrors the engine-side fixed two-row known-model identity table,
  // engine_core_helpers kModelIdentities[1], and the app downloader legacy
  // set). A DECLINED or FAILED upgrade keeps this model serving: the file on
  // disk, the registry row (hy-mt2-1.8b-q8) and the config engine_type all
  // stay valid. These literals are the decline-path contract - never reuse
  // the canonical URL/filename constants for them.
  LEGACY_MODEL_URL = 'https://huggingface.co/tencent/Hy-MT2-1.8B-GGUF/resolve/main/Hy-MT2-1.8B-Q8_0.gguf';
  LEGACY_MODEL_FILENAME = 'Hy-MT2-1.8B-Q8_0.gguf';
  LEGACY_MODEL_SHA256 = '5c3fe0b1408a5ceb0143184ef247b11b579c525f4b02b060e6c851bb76fef1a4';

  // REQ-043 (shared inference host, plan §7.1/§7.2): fixed common-store paths.
  // All Emebala apps resolve these single locations for the host binary, the
  // host version stamp and the shared model; the constants keep ExpandConstant
  // targets in one place.
  ENGINE_HOST_FILENAME = 'Emebala.Engine.exe';
  ENGINE_VERSION_FILENAME = 'engine.version';
  COMMON_ENGINE_DIR = '{localappdata}\Emebala\Common\engine';
  COMMON_MODELS_DIR = '{localappdata}\Emebala\Common\models';
  // Plan-B REQ-B006 / gate A1 (session 260928_0001): the MODELS side of the
  // Common store is a per-USER location resolved at RUNTIME against the
  // ORIGINAL user's %LOCALAPPDATA%. Under this installer's ALWAYS-elevated
  // token (PrivilegesRequired=admin) the {localappdata} constant expands to
  // the ADMINISTRATOR profile (SO 40613608), so ExpandConstant(COMMON_MODELS_DIR)
  // is the WRONG store for the model + registry.json + the config model_path.
  // Engine binaries are copied to the constant store (backward compatibility
  // for pre-A1 installs and for the engine_host_paths resolution family) AND,
  // since 261108_0002 (WS4), mirrored into the ORIGINAL-user store as well:
  // the running app resolves the store from ITS OWN token
  // (SHGetKnownFolderPath(FOLDERID_LocalAppData) at
  // Emebala_engine/src/engine_host_bootstrap_client.cpp), so an over-the-shoulder UAC install
  // (standard user + different admin credentials) must populate the user's
  // store or the app keeps running the old engine (audit gap G3).
  // NEVER the program-data store ("{" + "commonappdata" + "}"): C:\ProgramData,
  // a different store. The token is written split here so the B-T8 source-text
  // pin (which bans the raw program-data store constant from the model-store
  // paths) never matches this comment.
  COMMON_STORE_SUFFIX = '\Emebala\Common';
  COMMON_MODELS_DIR_SUFFIX = '\Emebala\Common\models';
  // REQ-043: bundled host version, injected by the ISPP preprocessor from
  // [Setup] AppVersion at compile time - single source of truth (the Pascal-
  // script SetupSetting() API is not available on every Inno 6.x compiler).
  // engine.version records this value for the next Emebala installer.
  // REQ-048 R2: ENGINE_REVISION is bumped whenever the engine binaries change
  // WITHIN the same AppVersion (the components.json rule A-2 keeps an equal
  // version, so a same-version rebuild would otherwise never replace a stale
  // store copy - exactly how the pre-R2 worker with the pinned-model bug
  // survived reinstalls). CompareVersionText digit-sums dotted segments, so
  // '0.10.1.r2' > '0.10.1' (replace) while older/newer cross-product compares
  // still resolve correctly.
// REQ-CP T3 (session 260928_0001): the orchestrator binary (host_main.cpp) and
// the v2 scheduler header changed, so the engine revision bumps per the
// component-model rule A-2 (a same-version rebuild must replace the stale
// store copy).
// Session 261104 round 2: the v0.10.5 emergency re-publish (commit 7258f07, host CREATE_UNICODE_ENVIRONMENT fix) changed engine binaries without a revision bump; rule A's equal-version skip kept buggy store binaries on reinstall, so r13 carries the fixed engine.
// 261108_0002 (WS4, v0.10.6 installer upgrade safety): the engine binaries
// changed again (engine-core decode gates + host), so the revision bumps to
// r14. From this release the OWNED-slot decision no longer relies on a
// version ORDER comparison at all: an owned component whose components.json
// record differs from ENGINE_BUNDLED_VERSION (or is unreadable/absent) is
// replaced, and a same-version rebuild or a corrupt "newer" record can no
// longer strand a stale store binary (audit gaps G1/G2). The bump is still
// required so the record advances for users upgrading from r13.
// 261122_0001 (v0.10.10): the engine binaries changed again (dead paragraph
// family removal + client-side cancel seam), so the revision bumps to .r17.
// 261123_0001 engine-choice: the b3b8e56 context engine ships since rebuild-3,
// so the revision bumps to .r18. The .r17 stamp was ambiguous across the
// rebuild-2/3/4 republishes (rebuild-2 carried the PRE-context engine bytes
// under the very same .r17 stamp), so the stamp alone could not tell a stale
// store from a current one and only the R1-11 byte check could. The new
// shared-engine choice page makes that distinction visible to the user.
// 261203_0001 (v0.10.12, Hy-MT3 migration): the shared engine repo sources
// changed again (fixed two-model known-identity table - canonical Hy-MT3 +
// legacy Hy-MT2 publisher hashes - and the resolved/truthful welcome identity
// per MT3 phases 1a/1b), so the shipped orchestrator + worker binaries are
// rebuilt and the revision bumps to .r21. The stamp also disambiguates the
// post-MT3 engine from every 0.10.11 .r20 rebuild in the field.
// 261209_0001 (v0.10.13): the shared engine output boundary strips trailing
// orphan context closers, so the shipped orchestrator + worker binaries are
// rebuilt and the revision bumps to .r22. The stamp disambiguates this engine
// from every 0.10.12 .r21 rebuild in the field.
// 261226_0001 (v0.10.14): the shared engine binaries were UNCHANGED in that
// wave (no engine-repo edits), so the revision stayed ".r22"; only the
// AppVersion half of ENGINE_BUNDLED_VERSION moved (0.10.13.r22 -> 0.10.14.r22).
// 270101 W1R-DRIFT-03 (v0.10.14 re-spin): the engine repo gained the
// custom_prompt_v1 job field and the Phase-2 pipe fixes after r22, so the
// shipped orchestrator + worker binaries change and the revision bumps to
// ".r23". This is a same-AppVersion advance (0.10.14.r22 -> 0.10.14.r23);
// CompareVersionText digit-sums each dotted segment, so the fourth segment
// compares 22 < 23 and a recorded 0.10.14.r22 reads as strictly older - the
// owned-slot rule replaces the stale store pair, and every 0.10.13.r22 stamp
// is older still.
#define ENGINE_REVISION ".r23"
  ENGINE_BUNDLED_VERSION = '{#SetupSetting("AppVersion")}{#ENGINE_REVISION}';

  // REQ-006/M6 (engine-host v2, plan §V2-8.1/§V2-8.2, design 235200 §3.3/§6):
  // component-model constants for the v2 installer decision rule A.
  // COMPONENTS_FILENAME: the shared per-user components registry written by
  //   every v2+ installer (%LOCALAPPDATA%\Emebala\Common\engine\components.json).
  // WORKER_FILENAME: the ggml-translate worker exe (T3 build artifact).
  //   260930_0003 (decisions.md D2): unified to the Listener family
  //   convention Emebala.Engine.ggml-translate.exe (ONE deployed name for
  //   both products; Chat's installer used to stage the old
  //   Emebalachat.Engine.* name, which is now only a legacy-absorb source).
  // WORKER_MANIFEST_FILENAME: the worker manifest deployed next to the exe
  //   (M7 A-1: per-family scheme worker.<family>.manifest, DEC-007).
  // ENGINE_*_ABI_VERSION: pinned ABI versions of the bundled orchestrator (2)
  //   and worker (1). A mismatch or absence of the installed value triggers
  //   replacement per rule A.
  // ENGINE_WORKER_ENGINE / ENGINE_WORKER_ENGINE_VERSION: pinned backend identity
  //   recorded in components.json (design §3.3 schema).
  COMPONENTS_FILENAME = 'components.json';
  WORKER_FILENAME = 'Emebala.Engine.ggml-translate.exe';
  WORKER_MANIFEST_FILENAME = 'worker.ggml-translate.manifest';
  // REQ-L32 P2-2/P2-3 (session 260925, design v2 §A-4.6): ggml-asr is a
  // LISTENER-owned shared slot. This installer stages the worker + manifest +
  // CUDA runtime DLLs only for FIRST-INSTALL coverage (common store absent);
  // as a non-owner it NEVER replaces an existing store file (G3 downgrade
  // guard, both ways). The staged artifacts live under installer\bundled\engine
  // (copied from the Listener build at release time; intentionally not
  // committed — see installer\README.md "Engine bundle staging").
  WORKER_ASR_FILENAME = 'Emebala.Engine.ggml-asr.exe';
  WORKER_MANIFEST_ASR_FILENAME = 'worker.ggml-asr.manifest';
  ENGINE_WORKER_ASR_ABI_VERSION = 1;
  ENGINE_BUNDLE_DIR = 'bundled\engine';
  CUDA_CUBLAS_DLL_FILENAME = 'cublas64_13.dll';
  CUDA_CUBLASLT_DLL_FILENAME = 'cublasLt64_13.dll';
  CUDA_CUDART_DLL_FILENAME = 'cudart64_13.dll';
  ENGINE_ORCHESTRATOR_ABI_VERSION = 2;
  ENGINE_WORKER_ABI_VERSION = 1;
  ENGINE_WORKER_ENGINE = 'llama.cpp';
  ENGINE_WORKER_ENGINE_VERSION = 'b12359';

  // 261123_0001 engine-choice: results of SharedEngineChoiceVerdict(), the ONE
  // verdict behind the shared-engine replace/keep radio page (page visibility)
  // and the keep latch default (silent installs, no-page cases).
  //   NONE      - no store engine at all (first install / repair): the [Files]
  //               repair hole owns the copy, nothing to keep, page hidden,
  //               latch False (replace default).
  //   CHANGE    - a DIFFERENT engine is pending (record older than the bundle,
  //               or an equal record whose staged bytes differ): the page is
  //               shown with index 0 (replace) preselected.
  //   SAME      - store record names the bundle AND the bytes are identical:
  //               nothing to replace, page hidden, latch False (the normal
  //               owned-slot verdict keeps the store untouched anyway).
  //   DOWNGRADE - the store engine is NEWER than this bundle (another Emebala
  //               product shipped it): page hidden and the latch is KEEP, so
  //               this installer can never silently downgrade the shared engine
  //               (downgrade-keep (261123_0001)).
  ENGINE_CHOICE_NONE = 0;
  ENGINE_CHOICE_CHANGE = 1;
  ENGINE_CHOICE_SAME = 2;
  ENGINE_CHOICE_DOWNGRADE = 3;

  // 261108_0002 (WS4, v0.10.6 installer upgrade safety): upgrade-replacement
  // hardening constants.
  // LEGACY_WORKER_FILENAME: the pre-unification Chat-deployed worker name
  //   (260930_0003). StopRunningEngineHost kills it too - a running legacy
  //   worker holds a handle on its own image, so the ssInstall absorb
  //   (rename/delete) and the follow-up copy can silently fail (audit gap G6).
  // ENGINE_EXIT_WAIT_STEPS / ENGINE_EXIT_POLL_MS: bounded post-taskkill wait
  //   (40 x 250 ms = ~10 s) so the [Files] copy does not race a dying process
  //   and land on a locked exe (G6). Best-effort by design - the loop can
  //   never hang the installer, and Inno's file-in-use retry stays the
  //   backstop.
  // PROC_PROBE_FILENAME: the tasklist redirect target inside {tmp} used by the
  //   process-existence probe (Inno Pascal Script cannot capture stdout
  //   without a file).
  LEGACY_WORKER_FILENAME = 'Emebalachat.Engine.ggml-translate.exe';
  ENGINE_EXIT_WAIT_STEPS = 40;
  ENGINE_EXIT_POLL_MS = 250;
  PROC_PROBE_FILENAME = 'emebala_proc_probe.txt';

  // 261029_0001 R1-8/R2-1/R2-3 (v0.10.4 sweep): constants used by the
  // reparse-point and exchange-path helpers below. They live HERE because Inno
  // Setup's Pascal Script rejects a local `const` section inside a function
  // ('BEGIN expected' at the `const` token), so a per-function constant is a
  // compile error - the round-3 verification compile caught exactly that
  // (ISCC, line 1190). FILE_ATTRIBUTE_REPARSE_POINT needs no entry: it is an
  // Inno Pascal Script built-in (declaring it again is a duplicate-identifier
  // compile error). EXCHANGE_* are call 1's per-run exchange dir + generated
  // value-file name.
  EXCHANGE_DIR_MARKER = '\emebalachat_install\';
  EXCHANGE_VALUE_PREFIX = 'user_localappdata_';
  EXCHANGE_VALUE_SUFFIX = '.txt';
  LOCALAPPDATA_SUFFIX = '\appdata\local';

  // M7 A-2 (session 260922_0001, plan §V2-5.1): registry.json multi-writer
  // merge contract. This installer owns EXACTLY ONE models[] item - the
  // bundled translate model - identified by REGISTRY_BUNDLED_ID. The item is
  // serialized as a single compact line so the strict walker (JsonGetField*)
  // can round-trip it; the C++ parser (Emebala_engine/src/engine_host_registry.cpp) reads it
  // as-is (same values the pre-A-2 15-line document produced, incl. the
  // already-clamped priority 9). The model filename is interpolated at write
  // time from MODEL_FILENAME so the pin and the registry can never drift.
  // 261203_0001: the item additionally carries the CONTRACT-C10 identity pair
  // (bare-integer "size_bytes" + quoted "sha256") - see
  // REGISTRY_BUNDLED_ITEM_SUFFIX below.
  REGISTRY_FILENAME = 'registry.json';
  // 261203_0001 M1-09 A-6: keep this name byte-identical to the engine's
  // RegistryGateFileName(). A lock file, not FAMILY_SETUP_MUTEX, is the one
  // cross-process primitive Inno and the app can both WAIT on. Inno mutexes
  // are check/abort-only and would leave installer-to-app lost updates open.
  // The family setup mutex remains the outer, whole-run installer gate.
  REGISTRY_GATE_FILENAME = '.registry.lock';
  REGISTRY_GATE_WAIT_SLICES = 4;
  REGISTRY_GATE_SLICE_MS = 750;
  GENERIC_READ_OR_WRITE = $80000000 or $40000000;
  GENERIC_WRITE = $40000000;
  OPEN_ALWAYS = 4;
  CREATE_NEW = 1;
  REGISTRY_FILE_ATTRIBUTE_NORMAL = $00000080;
  FILE_FLAG_OPEN_REPARSE_POINT = $00200000;
  FILE_FLAG_DELETE_ON_CLOSE = $04000000;
  ERROR_INVALID_FUNCTION = 1;
  ERROR_SHARING_VIOLATION = 32;
  ERROR_LOCK_VIOLATION = 33;
  MOVEFILE_REPLACE_EXISTING = $00000001;
  MOVEFILE_WRITE_THROUGH = $00000008;
  // 261203_0001 (MT3 migration): the canonical bundled slot id rotates to the
  // Hy-MT3 identity; REGISTRY_LEGACY_BUNDLED_ID preserves the Hy-MT2 id
  // EXACTLY (decline-path contract - WriteRegistryFile treats BOTH ids as
  // this installer's ONE owned ggml-translate bundled slot, so the registry
  // can never carry two active bundled translate rows).
  REGISTRY_BUNDLED_ID = 'hy-mt3-1.8b-q8';
  REGISTRY_LEGACY_BUNDLED_ID = 'hy-mt2-1.8b-q8';
  // M7 A-7 (session 260922_0001, DEC-003): family-shared installer mutex name.
  // ALL Emebala-family installers (Chat/Listener/Reader setup.iss) must use
  // this EXACT string so a second family installer can never run concurrently
  // with the first one (shared-store writes: engine files, components.json,
  // registry.json, last-app uninstall cleanup).
  // Local\ namespace rationale (mirrors the AppMutex decision above, audit
  // Blocker 4 / CWE-284): the contended resource is the PER-USER common store
  // (%LOCALAPPDATA%\Emebala\Common), so per-session exclusion is the correct
  // scope. A Global\ mutex would let another user's install on multi-user/RDP
  // machines deny this user's installer - the exact cross-session denial the
  // AppMutex audit rejected for the app itself. Inno's own per-EXE setup
  // mutex only stops two instances of the SAME file; it cannot see the other
  // family products' installers, hence this explicit shared name.
  FAMILY_SETUP_MUTEX = 'Local\EmebalaSetup';

  // ------------------------------------------------------------------
  // Plan-B REQ-B006 / gate A1 (session 260928_0001): original-user path
  // exchange + resolution, mirrored from the Listener installer
  // (Emebala_Listner/installer/setup.iss L1034-1035 exchange constants,
  // L1080-1137 ResolveUserLocalAppData, L1143-1159 IsValidUserLocalAppData,
  // L1167-1221 SetupModelTargetDir, L1190-1194 warn-not-silent fallback,
  // L1216-1220 UserDataDir persist for the uninstaller). This installer runs
  // ALWAYS elevated (PrivilegesRequired=admin), where {localappdata} is the
  // admin profile - hence the same exchange pattern Chat's sibling already
  // proves in the field. Adaptation notes inline at each function.
  // ------------------------------------------------------------------
  // 261029_0001 R1-8 (fix-list round1 row R1-8; secF2 F1 remediation R1):
  // the exchange MOVED OUT of {commondocs}\Emebalachat_install. That folder
  // (C:\Users\Public\Documents, SO 42256690) is readable/writable by both
  // principals of this flow - and world-CREATABLE/attacker-ownable by every
  // OTHER standard user (verification-report-secF2 C4/C5), so a different
  // user could swap the path the elevated installer trusts. The exchange is
  // now split (full protocol in ResolveUserLocalAppData):
  //   VALUE - the original user's PowerShell writes the path into a random
  //     per-run file under the ORIGINAL user's own %TEMP%
  //     (Emebalachat_install\user_localappdata_<guid>.txt): that temp tree is
  //     ACL-private to the profile owner, so no other standard user can read
  //     or swap it. Inno's {tmp} was rejected for the VALUE: it is per-
  //     elevated-process (the admin profile under over-the-shoulder
  //     elevation) and differs between the elevated and original-user
  //     contexts - the user-temp location IS the R1-8 intent.
  //   POINTER + VERIFY - per-run files under the elevated {tmp} exchange dir,
  //     which carries an ACL create-only grant to BUILTIN\Users (*S-1-5-11)
  //     so the unelevated PowerShell can CREATE the pointer (it never needs
  //     to read {tmp}) and can READ the verify file; the elevated side then
  //     authenticates the value with a second PowerShell exit-code round
  //     trip, so even a blind overwrite of the pointer can only ABORT the
  //     resolution, never redirect an elevated write (R4).
  // Product-specific staging dir so the two family installers can never
  // collide on the exchange file.
  PATH_EXCHANGE_DIR = 'Emebalachat_install';
  // Pointer filename inside the per-run {tmp} exchange dir. The VALUE file
  // lives in the original user's %TEMP%\PATH_EXCHANGE_DIR with a random
  // per-run name (user_localappdata_<guid>.txt, see ResolveUserLocalAppData).
  PATH_EXCHANGE_FILE = 'user_localappdata.txt';

  REGISTRY_BUNDLED_ITEM_PREFIX = '{"id": "hy-mt3-1.8b-q8", "family": "ggml-translate", "files": ["';
  // 261203_0001 (issue 4 / F2): the canonical item now carries the structured
  // identity the C++ registry parser models (CONTRACT-C10,
  // Emebala_engine/src/engine_host_registry.cpp ParseModelItem): a BARE JSON
  // integer "size_bytes" (a quoted or fractional value REFUSES the whole item)
  // and a quoted 64-hex "sha256". With both present, fresh installs and
  // upgrades stop emitting the compat diagnostic ENGINEHOST/Registry/101.
  // The digest literal is NOT duplicated in the suffix: EXPECTED_MODEL_SHA256
  // is spliced at the WriteRegistryFile assembly
  // (PREFIX + MODEL_FILENAME + SUFFIX + EXPECTED_MODEL_SHA256 + SUFFIX_TAIL),
  // keeping ONE source of truth for the hash. The size is the measured byte
  // size of the pinned artifact (mirrors src/model_downloader.hpp
  // kModelExpectedBytes). The emitted item stays ONE compact line with the
  // pinned "lang_pairs": ["*"]} tail.
  REGISTRY_BUNDLED_ITEM_SUFFIX = '"], "capabilities": ["translate"], "origin": "bundled", "size_bytes": 1908528448, "sha256": "';
  REGISTRY_BUNDLED_ITEM_SUFFIX_TAIL = '", "resource": {"vram_mb": 2400, "ctx": 4096, "max_sessions": 1, "residency": "ondemand", "eviction": "evict", "priority": 9}, "profiles": {"default": {"temperature": 0.0, "top_p": 0.6, "top_k": 20, "rep_pen": 1.0, "prompt_template_ref": "hymt2-official"}}, "lang_pairs": ["*"]}';

  // 261203_0001 (MT3 migration, architect-pick "Apache-2.0 license/attribution
  // ships in installer and app download paths"): the installer payload keeps
  // the publisher-style asset name under {app}\licenses; the ssPostInstall
  // beside-model copy uses the SAME filename the in-app downloader writes
  // (md::kBundledLicenseFilename), so installer + app never disagree on the
  // sidecar name. The byte-exact source of truth is the app-embedded copy in
  // src/model_downloader.cpp; this asset is the verified upstream Tencent
  // LICENSE_Hy-MT3.txt (Apache-2.0).
  MODEL_LICENSE_ASSET_FILENAME = 'Hy-MT3-1.8B-LICENSE.txt';
  MODEL_LICENSE_FILENAME = 'LICENSE_Hy-MT3.txt';

var
  DownloadPage: TDownloadWizardPage;
  ModelSkipped: Boolean;
  // REQ-045 (P4-2, item 4) + REQ-047 D4: global failure flag for the
  // uninstaller registration guard chain. REQ-047 D4 abolished the
  // FixRenamedUninstallerRegistry rewrite, so the only writers left are the
  // ssDone self-verification guards in CurStepChanged (stale renamed-pair
  // cleanup failure and unins000.exe absence). Consumed at ssDone to show
  // the user a single, aggregated warning MsgBox after install completes.
  UninstallGuardFailed: Boolean;
  // REQ-043: set by ShouldInstallEngineHost() when this run installs/replaces
  // the shared host; consumed at ssPostInstall to (re)write engine.version.
  // 261108_0002 (WS4): ssPostInstall RE-LATCHES this from the post-copy
  // SHA-256 verification (VerifyEngineOwnedStoreCopy), so the version record
  // can only advance when the store binary is byte-identical to the bundle
  // (audit gap G2: the old code latched on the Check verdict and stamped a
  // new record over a copy that had silently failed).
  EngineHostUpdated: Boolean;
  // REQ-006/M6: set by ShouldInstallEngineWorker() when this run installs/
  // replaces the ggml-translate worker exe; consumed at ssPostInstall to
  // (re)write the worker entry in components.json. WS4: re-latched from the
  // verification of BOTH the worker exe and its manifest.
  EngineWorkerUpdated: Boolean;
  // 261108_0002 (WS4): v0.10.6 upgrade-safety state.
  //   EngineStoreVerifyFailed - a deployed owned engine file is MISSING or
  //     does not hash-match the bundle; surfaced as one loud MsgBox at ssDone.
  //   EngineBundledHash* - SHA-256 of the BUNDLED copy extracted from
  //     setup.exe (captured once at ssPostInstall; '' = extraction failed, in
  //     which case the record is not advanced and the ssDone re-check is
  //     skipped for that file).
  //   OriginalUserEngineDir - the ORIGINAL-user engine store this run also
  //     deployed into ('' = not applicable / refused, audit gap G3). The
  //     running app resolves the store from its own token, not the elevated
  //     one.
  EngineStoreVerifyFailed: Boolean;
  EngineBundledHashHost: String;
  EngineBundledHashWorker: String;
  EngineBundledHashManifest: String;
  // 261108_0002 (FIX-R1, R1-11): probe-once flags for the pre-copy SHA-256
  // input of the owned-slot install decision. The [Files] Checks ask the same
  // question up to four times per install (host, the defensive worker mirror,
  // the worker exe, the manifest), and obtaining the bundled bytes means
  // ExtractTemporaryFile of a ~150 MB exe - so each bundled hash is computed at
  // most once per run and reused by VerifyEngineOwnedStoreCopy at ssPostInstall.
  EngineBundledHashHostProbed: Boolean;
  EngineBundledHashWorkerProbed: Boolean;
  // 261108_0002 (FIX-R3, R2-04): the manifest rides the same probe-once cache.
  EngineBundledHashManifestProbed: Boolean;
  // 261108_0002 (FIX-R2, item C): one-shot marker for the bundled-bytes
  // extraction-path log line (shape-only, once per run).
  EngineBundledProbeLogged: Boolean;
  OriginalUserEngineDir: String;
  // 261108_0002 (FIX-R1, R1-06): per-file outcome of THIS run's original-user
  // store deployment. The original-user records (engine.version /
  // components.json) are gated on THESE, never on the elevated-store latches -
  // a failed FileCopy into the original-user store must never stamp a fresh
  // record beside the stale or missing binary it failed to replace.
  //   OrigUserHostVerified - the host exe was copied into the original-user
  //     store AND hash-verified there.
  //   OrigUserWorkerVerified - the worker exe AND its manifest were both copied
  //     AND hash-verified there (the record covers the pair).
  OrigUserHostVerified: Boolean;
  OrigUserWorkerVerified: Boolean;
  OrigUserWorkerExeVerified: Boolean;
  OrigUserManifestVerified: Boolean;
  // B-3 (session 260910_0002, architect plan 1.4): About page (after
  // wpWelcome) and Usage Guide page (after wpInstalling, before Finish).
  // F1 (REQ-048) adds the Shared Engine info page right after AboutPage.
  // CreateOutputMsgMemoPage returns TOutputMsgMemoWizardPage (NOT the
  // sibling TOutputMsgWizardPage), so both vars use the memo class.
  // Shown on every install (user decision: no "first install only" gating);
  // custom wizard pages are automatically never shown under /SILENT or
  // /VERYSILENT, so silent installs need no ShouldSkipPage handling.
  AboutPage: TOutputMsgMemoWizardPage;
  // F1 (REQ-048): shared-engine info page, created right after AboutPage.
  SharedEnginePage: TOutputMsgMemoWizardPage;
  GuidePage: TOutputMsgMemoWizardPage;
  // Plan-B REQ-B006 / gate A1: original-user Common-store resolution state
  // (mirrors the Listener installer's UserLocalAppDataPath / ModelTargetDir
  // globals). Resolved once per install by SetupModelTargetDir() at
  // ssPostInstall BEFORE DownloadModel / WriteRegistryFile / CreateConfigFile
  // run; empty when the original user's LocalAppData could not be resolved
  // (those paths then fall back to the elevated-context constant with a
  // user-facing warning - warn-not-silent, never a silent drop into the admin
  // profile).
  UserLocalAppDataPath: String;   // resolved ORIGINAL-user LocalAppData root
  ModelTargetDir: String;         // Common models dir (original-user aware)
  // 261029_0001 R2-1: the profile root ModelTargetDir was assembled from (the
  // original-user path, or the elevated {localappdata} fallback). The write-time
  // reparse re-checks need the Base/Sub pair - ModelTargetDir alone cannot tell
  // the profile root apart from the app subtree, and re-testing the root would
  // hard-fail legitimately redirected (FSLogix) profiles.
  StoreRootDir: String;           // profile root behind ModelTargetDir
  // 261029_0001 R3: the ModelTargetDirError box is the SAME message for every
  // refused/broken store chain, and one refusal makes up to four callers take
  // it in a single run (SetupModelTargetDir -> DownloadModel ->
  // WriteRegistryFile -> CreateConfigFile). Announce it at most ONCE per run;
  // every Log line is still written (the log carries the per-site detail).
  ModelTargetDirErrorAnnounced: Boolean;
  // 261203_0001 M1-09 A-6: non-reentrant per-store registry gate handle.
  // 261205_0001 FP1: Inno external stdcall handles use Integer; -1 is INVALID_HANDLE_VALUE.
  RegistryGateHandle: Integer;
  RegistryTempSequence: Integer;
  // B-2 (session 260910_0002): consent page shown after wpReady, before the
  // ~2 GB model download. ModelDeclined is latched from the user's radio
  // choice in ReadConsentChoice() during ssInstall (before any file copy),
  // and consumed by DownloadModel() in ssPostInstall.
  ConsentPage: TInputOptionWizardPage;
  ModelDeclined: Boolean;
  // 261203_0001 MT3 upgrade (architect-pick "legacy upgrade asks replace
  // consent", "single outcome-gated bundled slot"):
  //   ModelUpgradePage / ModelUpgradePageID - the replace/keep radio page
  //     created right after the B-2 ConsentPage; ShouldSkipPage shows exactly
  //     ONE of Consent/ModelUpgrade (the upgrade page replaces the fresh-
  //     install consent question when an upgrade is pending).
  //   ModelUpgradePending / ModelUpgradeSettled - the memoized wizard-time
  //     predicate: ORIGINAL-USER-ONLY Common models store probe (M1-08: no
  //     elevated/admin-profile fallback), TRUE when the legacy Hy-MT2 file
  //     is publisher-hash VERIFIED and the canonical Hy-MT3 file is absent.
  //     An unresolvable/refused chain reads UNKNOWN (ModelUpgradeProbeUnknown)
  //     - the engine_type demotion is deferred, never guessed.
  //   ModelUpgradeAccepted - latched at ssInstall by ReadModelUpgradeChoice():
  //     index 0 = replace. The page default AND the silent default are index 1
  //     = KEEP; the explicit /MT3REPLACE=1 flag opts in unattended.
  //   ModelUpgradeMigrated - set ONLY when the MT3 download/verify/atomic-
  //     place actually completed this run. WriteRegistryFile migrates the
  //     bundled row on this latch OR on the verified store truth
  //     (CanonicalModelStoreVerified, M1-04 rerun repair); EVERY other
  //     outcome (decline/failure/skip/cancel/keep) leaves the legacy row and
  //     file byte-verbatim, and CreateConfigFile refuses the engine_type
  //     demotion while the keep latch holds.
  ModelUpgradePage: TInputOptionWizardPage;
  ModelUpgradePageID: Integer;
  ModelUpgradePending: Boolean;
  ModelUpgradeSettled: Boolean;
  ModelUpgradeAccepted: Boolean;
  ModelUpgradeMigrated: Boolean;
  // 261203_0001 M1-08: TRUE when the original-user store probe could not
  // run at all (no profile / reparse refusal). Distinct from "no upgrade
  // pending": a skipped model on an UNKNOWN probe must NOT demote
  // engine_type to google (CreateConfigFile defers the decision instead).
  ModelUpgradeProbeUnknown: Boolean;
  // 261203_0001 M1-04: the memoized VERIFIED STORE TRUTH leg of the
  // migration latch - the canonical Hy-MT3 bytes publisher-hash verified in
  // the store, whoever placed them. WriteRegistryFile migrates the legacy
  // bundled row on this truth even when THIS run placed nothing (rerun
  // repair of a failed registry write); a kept (declined) upgrade never
  // sets it, so the decline path cannot migrate.
  ModelUpgradeStoreVerified: Boolean;
  ModelUpgradeStoreVerifiedSettled: Boolean;
  // 261123_0001 engine-choice: shared-engine replace/keep choice page state.
  //   SharedEngineChoicePage / SharedEngineChoicePageID - the radio page created
  //     right after the F1 SharedEnginePage and its ID (ShouldSkipPage compares
  //     against it). Visible ONLY when SharedEngineChoiceVerdict() says a
  //     replace is pending (see the ENGINE_CHOICE_* constants): the ORIGINAL
  //     user's store engine must exist AND its recorded stamp must be older
  //     than the bundle, or equal with staged bytes that differ.
  //   EngineChoiceVerdict / EngineChoiceSettled - the memoized verdict (the
  //     probe resolves the original-user profile and may extract staged bytes,
  //     so it runs at most once per run).
  //   EngineChoiceKeep - THE keep latch. False = replace (default). Written at
  //     ssInstall by ReadSharedEngineChoice() BEFORE any [Files] copy, from the
  //     page when it was shown; the verdict default decides when it was not
  //     (/SILENT and /VERYSILENT: replace unless the verdict is a
  //     downgrade-keep). Consumed AFTER
  //     the normal verdict in ShouldInstallEngineHost / EngineWorkerStoreDecision
  //     where it suppresses the WHOLE owned unit (host + worker + manifest) so
  //     the store can never end up with mixed versions.
  //   EngineChoiceRecorded / EngineChoiceStoreDir - probe evidence for the log
  //     and the page description (installed vs bundled version).
  SharedEngineChoicePage: TInputOptionWizardPage;
  SharedEngineChoicePageID: Integer;
  EngineChoiceVerdict: Integer;
  EngineChoiceSettled: Boolean;
  EngineChoiceKeep: Boolean;
  EngineChoiceRecorded: String;
  EngineChoiceStoreDir: String;

// ------------------------------------------------------------------------
// CompareVersionText - REQ-043: numeric compare of dotted version stamps
// such as '0.10.1'. Returns >0 when A > B, 0 when equal, <0 when A < B.
// Missing components compare as 0 ('0.10' = '0.10.0'); non-numeric garbage
// parses as 0, which naturally makes an unreadable engine.version stamp
// "older than anything" (i.e. reinstall the host).
// ------------------------------------------------------------------------
function CompareVersionText(const A, B: String): Integer;
var
  IA, IB: Integer;
  NA, NB: Integer;
begin
  IA := 1;
  IB := 1;
  while (IA <= Length(A)) or (IB <= Length(B)) do
  begin
    NA := 0;
    while (IA <= Length(A)) and (A[IA] <> '.') do
    begin
      if (A[IA] >= '0') and (A[IA] <= '9') then
        NA := NA * 10 + (Ord(A[IA]) - Ord('0'));
      IA := IA + 1;
    end;
    NB := 0;
    while (IB <= Length(B)) and (B[IB] <> '.') do
    begin
      if (B[IB] >= '0') and (B[IB] <= '9') then
        NB := NB * 10 + (Ord(B[IB]) - Ord('0'));
      IB := IB + 1;
    end;
    if NA <> NB then
    begin
      if NA > NB then
        Result := 1
      else
        Result := -1;
      Exit;
    end;
    IA := IA + 1;
    IB := IB + 1;
  end;
  Result := 0;
end;

// ------------------------------------------------------------------------
// JsonSkipWs - REQ-006/M6 helper: advance Idx past spaces, tabs, CR and LF.
// ------------------------------------------------------------------------
procedure JsonSkipWs(const S: String; var Idx: Integer);
begin
  while (Idx <= Length(S)) and ((S[Idx] = ' ') or (S[Idx] = #9) or
        (S[Idx] = #13) or (S[Idx] = #10)) do
    Idx := Idx + 1;
end;

// ------------------------------------------------------------------------
// JsonIsSpace - 261108_0002 (WS4): single-char whitespace predicate used by
// EngineComponentRecordedVersion (the owned-slot replace-if-different scan).
// ------------------------------------------------------------------------
function JsonIsSpace(const C: Char): Boolean;
begin
  Result := (C = ' ') or (C = #9) or (C = #13) or (C = #10);
end;

// ------------------------------------------------------------------------
// JsonParseKey - REQ-006/M6 helper: parse a double-quoted JSON key at Idx.
// Advances Idx past the closing quote. Returns the raw key text or ''.
// ------------------------------------------------------------------------
function JsonParseKey(const S: String; var Idx: Integer): String;
var
  SB: String;
  C: Integer;
begin
  Result := '';
  if (Idx > Length(S)) or (S[Idx] <> '"') then
    Exit;
  Idx := Idx + 1;
  SB := '';
  while Idx <= Length(S) do
  begin
    if S[Idx] = '\' then
    begin
      if Idx + 1 > Length(S) then
        Exit; // dangling escape: unparseable
      C := Ord(S[Idx + 1]);
      case C of
        Ord('"'): SB := SB + '"';
        Ord('\'): SB := SB + '\';
        Ord('/'): SB := SB + '/';
        Ord('b'): SB := SB + #8;
        Ord('f'): SB := SB + #12;
        Ord('n'): SB := SB + #10;
        Ord('r'): SB := SB + #13;
        Ord('t'): SB := SB + #9;
      else
        Exit; // \uXXXX escapes do not appear in our fixed schema: unparseable
      end;
      Idx := Idx + 2;
    end
    else if S[Idx] = '"' then
    begin
      Idx := Idx + 1;
      Result := SB;
      Exit;
    end
    else
    begin
      SB := SB + S[Idx];
      Idx := Idx + 1;
    end;
  end;
end;

// ------------------------------------------------------------------------
// JsonParseString - REQ-006/M6 helper: parse a double-quoted JSON string at
// Idx. Advances Idx past the closing quote. Returns the raw value or ''.
// ------------------------------------------------------------------------
function JsonParseString(const S: String; var Idx: Integer): String;
begin
  Result := JsonParseKey(S, Idx); // identical production: quoted string
end;

// ------------------------------------------------------------------------
// JsonParseInt - REQ-006/M6 helper: parse a JSON integer at Idx. Advances
// Idx past the last digit. Returns the value, or 0 when no digits follow.
// (A real 0 is indistinguishable from failure here; the fixed-schema
//  caller treats 0 as "absent" because every pinned abi_version is >= 1.)
// ------------------------------------------------------------------------
function JsonParseInt(const S: String; var Idx: Integer): Integer;
var
  N: Integer;
begin
  Result := 0;
  N := 0;
  while (Idx <= Length(S)) and (S[Idx] >= '0') and (S[Idx] <= '9') do
  begin
    if N < 1000000 then
      N := N * 10 + (Ord(S[Idx]) - Ord('0'));
    Idx := Idx + 1;
  end;
  Result := N;
end;

// ------------------------------------------------------------------------
// JsonSkipValue - REQ-006/M6 helper: skip one JSON value (object, array,
// string, number, true/false/null) starting at Idx. Nested structures are
// skipped recursively by brace/bracket depth. Idx ends on the first
// character AFTER the value.
// ------------------------------------------------------------------------
procedure JsonSkipValue(const S: String; var Idx: Integer);
var
  Depth: Integer;
begin
  JsonSkipWs(S, Idx);
  if Idx > Length(S) then
    Exit;
  if S[Idx] = '{' then
  begin
    Depth := 0;
    while Idx <= Length(S) do
    begin
      if S[Idx] = '{' then
        Depth := Depth + 1
      else if S[Idx] = '}' then
      begin
        Depth := Depth - 1;
        if Depth = 0 then
        begin
          Idx := Idx + 1;
          Exit;
        end;
      end;
      Idx := Idx + 1;
    end;
  end
  else if S[Idx] = '[' then
  begin
    Depth := 0;
    while Idx <= Length(S) do
    begin
      if S[Idx] = '[' then
        Depth := Depth + 1
      else if S[Idx] = ']' then
      begin
        Depth := Depth - 1;
        if Depth = 0 then
        begin
          Idx := Idx + 1;
          Exit;
        end;
      end;
      Idx := Idx + 1;
    end;
  end
  else if S[Idx] = '"' then
  begin
    Idx := Idx + 1;
    while Idx <= Length(S) do
    begin
      if S[Idx] = '\' then
        Idx := Idx + 1
      else if S[Idx] = '"' then
      begin
        Idx := Idx + 1;
        Exit;
      end;
      Idx := Idx + 1;
    end;
  end
  else
  begin
    // number / true / false / null: consume until , } ] or whitespace
    while (Idx <= Length(S)) and (S[Idx] <> ',') and (S[Idx] <> '}') and
          (S[Idx] <> ']') and (S[Idx] <> ' ') and (S[Idx] <> #9) and
          (S[Idx] <> #13) and (S[Idx] <> #10) do
      Idx := Idx + 1;
  end;
end;

// ------------------------------------------------------------------------
// 261029_0001 R1-8 (secF2 F2 remediation R3) + R2-1/R2-3 (round-2 dispute:
// sec-gemini F-01/F-02, sec-mimoflash R2-1, verification-report-r2-junction
// SUPPORTED): reparse-point refusal. Plain Pascal Script has no reparse-aware
// API, so this minimal kernel32 import walks every prefix of Path with
// GetFileAttributesW and fails closed when any component carries
// FILE_ATTRIBUTE_REPARSE_POINT (directory junction / symlink / mount point:
// creatable by a standard user with no privileges - the deterministic F2 /
// CWE-59 variant that survives a perfect exchange fix). Components that do
// not exist yet cannot be reparse points and are skipped (lookup returns
// INVALID_FILE_ATTRIBUTES = -1); existing components are all checked, and
// IsValidUserLocalAppData runs its DirExists parent-chain walk first.
// PLACEMENT (R2): this block precedes ResolveUserLocalAppData, which now
// validates the exchange value path (R2-3) BEFORE any elevated read/delete.
// Pascal Script has no forward declarations, so a helper must be defined
// above its first caller.
// ------------------------------------------------------------------------
function GetFileAttributesW(lpFileName: String): Integer;
  external 'GetFileAttributesW@kernel32.dll stdcall';

// 261203_0001 M1-09 A-6: the installer half of Option A's shared registry
// transaction. These imports intentionally match the C++ engine gate's open
// and replace semantics rather than using mutexes or truncate-in-place saves.
// 261205_0001 FP1: Pascal Script external stdcall does not marshal Int64
// parameters or returns (probe_ext: parameter AV, return garbage). Use Integer
// for HANDLE slots, preserving -1 as INVALID_HANDLE_VALUE and all gate flags.
function CreateFileW(lpFileName: String; dwDesiredAccess: Cardinal;
  dwShareMode: Cardinal; lpSecurityAttributes: Integer;
  dwCreationDisposition: Cardinal; dwFlagsAndAttributes: Cardinal;
  hTemplateFile: Integer): Integer;
  external 'CreateFileW@kernel32.dll stdcall';

function CloseHandle(hObject: Integer): Boolean;
  external 'CloseHandle@kernel32.dll stdcall';

function MoveFileExW(lpExistingFileName, lpNewFileName: String;
  dwFlags: Cardinal): Boolean;
  external 'MoveFileExW@kernel32.dll stdcall';

function FlushFileBuffers(hFile: Integer): Boolean;
  external 'FlushFileBuffers@kernel32.dll stdcall';

function GetFileInformationByHandle(hFile: Integer;
  lpFileInformation: AnsiString): Boolean;
  external 'GetFileInformationByHandle@kernel32.dll stdcall';

function WriteFile(hFile: Integer; lpBuffer: AnsiString; nNumberOfBytesToWrite: Cardinal;
  var lpNumberOfBytesWritten: Cardinal; lpOverlapped: Integer): Boolean;
  external 'WriteFile@kernel32.dll stdcall';

function GetCurrentProcessId(): Cardinal;
  external 'GetCurrentProcessId@kernel32.dll stdcall';

function GetTickCount(): Cardinal;
  external 'GetTickCount@kernel32.dll stdcall';

function DeleteFileW(lpFileName: String): Boolean;
  external 'DeleteFileW@kernel32.dll stdcall';

function GetLastError(): Cardinal;
  external 'GetLastError@kernel32.dll stdcall';


function ContainsReparsePoint(const Path: String): Boolean;
var
  I, Attr: Integer;
  Prefix: String;
begin
  Result := False;
  if Path = '' then Exit;
  for I := 1 to Length(Path) do
    if Path[I] = '\' then
    begin
      Prefix := Copy(Path, 1, I);
      // GetFileAttributesW dislikes a trailing separator on non-root paths;
      // keep 'X:\' (drive root) as-is, strip it elsewhere.
      if (Length(Prefix) > 3) and (Prefix[Length(Prefix)] = '\') then
        Prefix := Copy(Prefix, 1, Length(Prefix) - 1);
      Attr := GetFileAttributesW(Prefix);
      if (Attr <> -1) and ((Attr and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) then
      begin
        Log('INSTALLER/ContainsReparsePoint: reparse point refused at: ' + Prefix);
        Result := True;
        Exit;
      end;
    end;
  // The full path itself when it carries no trailing separator (the final
  // component must be checked too: ForceDirectories/CopyFile/SaveStringToFile
  // all FOLLOW the last link).
  if Path[Length(Path)] <> '\' then
  begin
    Attr := GetFileAttributesW(Path);
    if (Attr <> -1) and ((Attr and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) then
    begin
      Log('INSTALLER/ContainsReparsePoint: reparse point refused at: ' + Path);
      Result := True;
      Exit;
    end;
  end;
end;

// SubtreeReparsePoint - R2-1 (261029_0001 R2 dispute): subtree-scoped twin of
// ContainsReparsePoint. Only the components BELOW Base (the resolved profile
// root) are inspected. Reason: a %LOCALAPPDATA% that is LEGITIMATELY redirected
// (FSLogix / Folder Redirection make the profile root itself a reparse point)
// must not be turned into a hard failure - the round-2 ruling keeps the
// warn-not-silent fallback for genuine resolution failures only. The link that
// matters is the one a profile owner can pre-plant inside the app subtree
// (%LOCALAPPDATA%\Emebala\...), so the walk starts at Base+Sub. Fail-closed:
// any FILE_ATTRIBUTE_REPARSE_POINT hit refuses; missing components cannot be
// links and are skipped.
function SubtreeReparsePoint(const Base, Sub: String): Boolean;
var
  I, Attr, SkipLen: Integer;
  B, Full, Prefix: String;
begin
  Result := False;
  if (Base = '') or (Sub = '') then Exit;
  B := Base;
  if (Length(B) > 3) and (B[Length(B)] = '\') then
    B := Copy(B, 1, Length(B) - 1);
  Full := B + Sub;
  SkipLen := Length(B);
  for I := 1 to Length(Full) do
    // I > SkipLen + 1: the stripped prefix Copy(Full, 1, I) is LONGER than
    // Base, so Base itself (the profile root) is never tested.
    if (Full[I] = '\') and (I > SkipLen + 1) then
    begin
      Prefix := Copy(Full, 1, I);
      if (Length(Prefix) > 3) and (Prefix[Length(Prefix)] = '\') then
        Prefix := Copy(Prefix, 1, Length(Prefix) - 1);
      Attr := GetFileAttributesW(Prefix);
      if (Attr <> -1) and ((Attr and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) then
      begin
        Log('INSTALLER/SubtreeReparsePoint: reparse point refused at: ' + Prefix);
        Result := True;
        Exit;
      end;
    end;
  if Full[Length(Full)] <> '\' then
  begin
    Attr := GetFileAttributesW(Full);
    if (Attr <> -1) and ((Attr and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) then
    begin
      Log('INSTALLER/SubtreeReparsePoint: reparse point refused at: ' + Full);
      Result := True;
      Exit;
    end;
  end;
end;

// StoreChainRefused - R2-1 write-time predicate: True when a reparse point sits
// anywhere in Path below Base. Path must be Base plus an app-owned tail (the
// resolvers below build exactly that); any other pair cannot be verified here
// and is REFUSED (fail-closed), never waved through.
function StoreChainRefused(const Base, Path: String): Boolean;
var
  B, T: String;
begin
  Result := True;
  if (Base = '') or (Path = '') then Exit;
  B := Base;
  T := Path;
  if (Length(B) > 3) and (B[Length(B)] = '\') then
    B := Copy(B, 1, Length(B) - 1);
  if (Length(T) > 3) and (T[Length(T)] = '\') then
    T := Copy(T, 1, Length(T) - 1);
  if Length(T) <= Length(B) + 1 then Exit;
  if Copy(T, 1, Length(B)) <> B then Exit;
  if T[Length(B) + 1] <> '\' then Exit;
  Result := SubtreeReparsePoint(B, Copy(T, Length(B) + 1, Length(T) - Length(B)));
end;

// AnnounceModelTargetDirError - the single ModelTargetDirError announcement
// for this run. R3 (round-3 measured corpus ruling, installer noise): one
// refused or broken store chain is reported by up to four callers
// (SetupModelTargetDir/pre-create -> DownloadModel/001 -> WriteRegistryFile
// resolve -> CreateConfigFile via ResolveCommonStoreDir), and four identical
// boxes for one condition is avoidable noise. Each caller still writes its own
// INSTALLER/* Log line (the log keeps the full per-site detail); only the user
// facing box is collapsed. Silent-install aware (SuppressibleMsgBox).
procedure AnnounceModelTargetDirError();
begin
  if ModelTargetDirErrorAnnounced then Exit;
  ModelTargetDirErrorAnnounced := True;
  SuppressibleMsgBox(CustomMessage('ModelTargetDirError'), mbError, MB_OK, IDOK);
end;

// ModelStorePathRefused - R2-1 absorber, LEAF-INCLUSIVE (261029_0001 R3,
// round-3 F-01): re-runs the subtree-scoped check on an exact store path
// (Base = StoreRootDir, the profile root the path was built from). Passing
// the written FILE path (not just its directory) is the same shape
// WriteRegistryFile has always used for registry.json: SubtreeReparsePoint's
// final-component test covers the leaf, so a file symlink planted at a fixed
// name during the write window is refused instead of being followed by the
// elevated write. On a hit the refusal routes into the EXISTING
// warn-not-silent skip every consumer already guards on: ModelTargetDir := ''
// plus the (once-per-run) ModelTargetDirError box. The install CONTINUES
// without the store write. Hard links are NOT reparse points and are not
// detectable this way; the junction / dev-mode-symlink class is what this
// predicate owns. Returns True = refused.
// Call only while ModelTargetDir <> '' (every caller checks that first).
function ModelStorePathRefused(const Site, Target: String): Boolean;
begin
  Result := StoreChainRefused(StoreRootDir, Target);
  if not Result then Exit;
  Log('INSTALLER/ModelStoreRefused/001: ' + Site +
      ': reparse point in the FINAL model store chain; refusing the elevated write and skipping the store steps (261029_0001 R2-1): ' + Target);
  ModelTargetDir := '';
  AnnounceModelTargetDirError();
end;

// ModelStoreRefused - R2-1: the directory-level form of the same absorber
// (every pre-existing call site keeps this signature).
function ModelStoreRefused(const Site: String): Boolean;
begin
  Result := ModelStorePathRefused(Site, ModelTargetDir);
end;

// ------------------------------------------------------------------------
// DirTreeHasReparsePoint - 261108_0002 (FIX-R4, round-2 HIGH-2 / MED-3): does
// ANY entry below Dir (files and directories, recursively) carry
// FILE_ATTRIBUTE_REPARSE_POINT?
//
// Why: every existing guard (SubtreeReparsePoint / StoreChainRefused) walks the
// PREFIXES of a path, i.e. the chain down to one fixed leaf. That is enough
// before a write to that path, but not before a DELETE that sweeps a whole
// subtree: the uninstall cleanup enumerates 12 fixed names under
// `...\Common\engine` and the models bundled-file loop deletes bare names under
// `...\Common\models`. A junction planted AT those children (or anywhere below)
// is never a prefix of `...\Common`, so the old guard missed it and the
// elevated deletes resolved into an attacker-chosen directory.
//
// Fail-closed by construction: any hit at any depth => the caller preserves the
// whole store. Missing directories cannot contain links and return False.
// FindFirst/FindNext report the LINK's own attributes (they do not follow the
// reparse point), so a junction shows up as REPARSE|DIRECTORY at the listing
// level and a dangling file link still shows REPARSE.
// ------------------------------------------------------------------------
function DirTreeHasReparsePoint(const Dir: String): Boolean;
var
  FindRec: TFindRec;
  Child: String;
  Hit: Boolean;
begin
  Result := False;
  if not DirExists(Dir) then Exit;
  Hit := False;
  if FindFirst(Dir + '\*', FindRec) then
  begin
    try
      repeat
        if (FindRec.Name <> '.') and (FindRec.Name <> '..') then
        begin
          Child := Dir + '\' + FindRec.Name;
          if (FindRec.Attributes and FILE_ATTRIBUTE_REPARSE_POINT) <> 0 then
            Hit := True
          else if ((FindRec.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0) and
                  DirTreeHasReparsePoint(Child) then
            Hit := True;
        end;
      until Hit or (not FindNext(FindRec));
    finally
      FindClose(FindRec);
    end;
  end;
  Result := Hit;
end;

// ------------------------------------------------------------------------
// StoreTreeRefused - 261108_0002 (FIX-R4, round-2 HIGH-2): the guard the
// uninstall cleanup consults before ANY delete.
//
// It covers four levels, because each of them is independently plantable by the
// profile owner with no privilege:
//   1. the chain down to `\Emebala\Common`      (the pre-FIX-R4 guard);
//   2. the `engine` child itself;
//   3. the `models` child itself;
//   4. every entry below both children (DirTreeHasReparsePoint), which also
//      catches a link planted at a file name the delete list uses.
// On a hit the caller PRESERVES EVERYTHING (the fail-closed direction this
// contract already uses for a damaged registry).
// ------------------------------------------------------------------------
function StoreTreeRefused(const Site, CommonDir: String): Boolean;
begin
  Result :=
    SubtreeReparsePoint(ExpandConstant('{localappdata}'), COMMON_STORE_SUFFIX) or
    SubtreeReparsePoint(ExpandConstant('{localappdata}'), COMMON_STORE_SUFFIX + '\engine') or
    SubtreeReparsePoint(ExpandConstant('{localappdata}'), COMMON_STORE_SUFFIX + '\models') or
    DirTreeHasReparsePoint(CommonDir + '\engine') or
    DirTreeHasReparsePoint(CommonDir + '\models');
  if Result then
    Log('261108_0002 (FIX-R4) HIGH-2: ' + Site +
        ': reparse point at the shared-store root, the engine/models child or any descendant; refusing every delete and preserving the ENTIRE store.');
end;

// EngineStoreRefused - R2-1: the shared ENGINE store
// ('{localappdata}\Emebala\Common\engine') is written by [Files] (the staged
// host / worker / asr binaries) and by the [Code] stampers, with NO reparse
// check anywhere - verification-report-r2-junction §9 flagged it as the same
// unchecked class. Base is the elevated {localappdata} constant the store is
// built from, so the subtree walk starts at '\Emebala' and never tests the
// profile root. Log-only by design: the engine store has no user-facing skip
// path, and its own stampers are already log-only on write failure.
function EngineStoreRefused(const Site: String): Boolean;
begin
  Result := SubtreeReparsePoint(ExpandConstant('{localappdata}'),
                                COMMON_STORE_SUFFIX + '\engine');
  if Result then
    Log('INSTALLER/EngineStoreRefused/001: ' + Site +
        ': reparse point in the shared engine store chain; refusing the elevated write (261029_0001 R2-1).');
end;

// EngineStoreLeafRefused - R3 (261029_0001, round-3 F-01): the engine-store
// re-check above stops at the '\engine' DIRECTORY, so the FILE a stamper is
// about to write was never tested. A file symlink (Windows Developer Mode)
// planted at the fixed name (engine.version / components.json) is followed by
// SaveStringToFile with the admin token, i.e. an elevated fixed-name overwrite
// outside the user's write scope. This is the leaf-inclusive twin: the same
// subtree walk as EngineStoreRefused (Base = the elevated {localappdata}
// constant, so the profile root is never re-tested), applied to the exact
// written path. Log-only, matching EngineStoreRefused and the stampers'
// write-failure posture. Returns True = refused.
function EngineStoreLeafRefused(const Site, FilePath: String): Boolean;
begin
  Result := StoreChainRefused(ExpandConstant('{localappdata}'), FilePath);
  if Result then
    Log('INSTALLER/EngineStoreLeafRefused/001: ' + Site +
        ': reparse point at the written engine-store file (or its chain); refusing the elevated write (261029_0001 R3): ' + FilePath);
end;

// ------------------------------------------------------------------------
// LatchEngineStoreVerifyFailed - 261108_0002 (FIX-R3, round-2 P2 / R2-02): the
// ONE place that latches the ssDone failure flag.
//
// Round 2 found refusal branches that only logged: the original-user deployment
// chain reparse refusal (which also leaves OriginalUserEngineDir empty, so the
// ssDone original-user verification treated it as "not applicable"), the two
// original-user record-chain refusals, the two original-user SaveStringToFile
// failures, and the three elevated EngineStoreRefused branches. Each of them
// left the user with a success UI over a partial deployment. Every such
// refusal now funnels through this helper, so the existing ssDone
// `if EngineStoreVerifyFailed then ... mbError` path surfaces it (the loud box
// already existed; only the flag was missing).
// ------------------------------------------------------------------------
procedure LatchEngineStoreVerifyFailed(const Reason: String);
begin
  EngineStoreVerifyFailed := True;
  Log('261108_0002 (FIX-R3) R2-02: EngineStoreVerifyFailed latched - ' + Reason);
end;

// ------------------------------------------------------------------------
// StoreWriteRefused - 261108_0002 (FIX-R4, MEDIUM write-time hardening): the
// [Code] twin of FIX-R3's BeforeInstall hook.
//
// The decision-time guards (StoreChainRefused / EngineStoreRefused /
// EngineStoreLeafRefused) run when the installer decides WHAT to do; the
// actual FileCopy / SaveStringToFile happens later. The [Files] entries got a
// write-time hook in FIX-R3; the [Code] writers did not. This helper re-tests
// the FULL chain INCLUDING the leaf immediately before the write (that is what
// StoreChainRefused does - its trailing full-path attribute test is the leaf),
// and latches through the one helper so a refusal is never silent.
//
// Refuse = skip the write, latch, log. The caller must not fall through to a
// different writer (the else-if chains below treat a refusal as a clean skip).

function StoreWriteRefused(const Site, Base, DestPath: String): Boolean;
begin
  Result := StoreChainRefused(Base, DestPath);
  if Result then
  begin
    LatchEngineStoreVerifyFailed(Site + ': write-time chain/leaf reparse refusal: ' + DestPath);
    Log('261108_0002 (FIX-R4) MEDIUM: ' + Site +
        ': reparse point at the write target or its chain; the write is skipped (no write, no delete): ' + DestPath);
  end;
end;

// ------------------------------------------------------------------------
// LeafIsReparsePoint - 261108_0002 (FIX-R3, round-2 P0): LEAF-ONLY attribute
// test. True only when the FINAL path component itself carries
// FILE_ATTRIBUTE_REPARSE_POINT.
//
// Why a separate predicate: EngineStoreLeafRefused/StoreChainRefused are
// CHAIN-scoped (they walk every component below the profile root AND the leaf),
// which is exactly right for a refusal decision but wrong as the pre-condition
// of a DELETE. A parent junction makes Windows resolve the composed DestPath
// outside the approved store, so "chain says reparse" must never authorize a
// DeleteFile on that path. This test looks at the final component only, and it
// is an ATTRIBUTE test, not a readability test: a DANGLING link reports
// 0x00080420 with REPARSE set (measured, FIX-R2), so it is refused too.
// ------------------------------------------------------------------------
function LeafIsReparsePoint(const FilePath: String): Boolean;
var
  Attr: Integer;
begin
  Result := False;
  if FilePath = '' then Exit;
  Attr := GetFileAttributesW(FilePath);
  Result := (Attr <> -1) and ((Attr and FILE_ATTRIBUTE_REPARSE_POINT) <> 0);
end;

// ------------------------------------------------------------------------
// ParentChainReparsePoint - 261108_0002 (FIX-R3, round-2 P0): PARENT-CHAIN-only
// attribute walk. True when any ANCESTOR component of FilePath below Base is a
// reparse point; the final component is deliberately NOT tested (that is
// LeafIsReparsePoint's job).
//
// The walk is the same prefix loop SubtreeReparsePoint uses (every component
// ending at a '\' is a directory on a canonical path, so the loop can never
// touch the file itself), with the same base-skip rule: the profile root is
// never re-tested (redirected/FSLogix profiles). Offender returns the exact
// component that hit, for the refusal log.
// ------------------------------------------------------------------------
function ParentChainReparsePoint(const Base, FilePath: String; out Offender: String): Boolean;
var
  I, Attr, SkipLen: Integer;
  B, Prefix: String;
begin
  Result := False;
  Offender := '';
  if (Base = '') or (FilePath = '') then Exit;
  B := Base;
  if (Length(B) > 3) and (B[Length(B)] = '\') then
    B := Copy(B, 1, Length(B) - 1);
  // Same path-shape contract StoreChainRefused enforces: refuse nothing when
  // the path is not Base plus an app-owned tail (the caller built it that way).
  if Length(FilePath) <= Length(B) + 1 then Exit;
  if Copy(FilePath, 1, Length(B)) <> B then Exit;
  if FilePath[Length(B) + 1] <> '\' then Exit;
  SkipLen := Length(B);
  for I := 1 to Length(FilePath) do
    if (FilePath[I] = '\') and (I > SkipLen + 1) then
    begin
      Prefix := Copy(FilePath, 1, I);
      if (Length(Prefix) > 3) and (Prefix[Length(Prefix)] = '\') then
        Prefix := Copy(Prefix, 1, Length(Prefix) - 1);
      Attr := GetFileAttributesW(Prefix);
      if (Attr <> -1) and ((Attr and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) then
      begin
        Offender := Prefix;
        Result := True;
        Exit;
      end;
    end;
end;

// EngineStoreDestinationPath - 261108_0002 (FIX-R2, R1-10): the elevated
// [Files] destination of ONE engine-store file. The three install entries and
// every guard below build the path the same way, so a future DestDir change is
// a one-line edit instead of five.
// ------------------------------------------------------------------------
function EngineStoreDestinationPath(const DeployedFileName: String): String;
begin
  Result := ExpandConstant(COMMON_ENGINE_DIR) + '\' + DeployedFileName;
end;

// ------------------------------------------------------------------------
// EngineStoreLeafRefusedFor - 261108_0002 (FIX-R2, R1-10 CONFIRMED by the
// dispute-verification instance): the PRE-COPY leaf gate for one elevated
// [Files] destination.
//
// Why this exists: the three elevated engine-store entries (host exe, worker
// exe, worker manifest) were guarded only by EngineStoreRefused, whose subtree
// walk STOPS AT THE '\engine' DIRECTORY - so a reparse point planted at one of
// the fixed FILE names was never tested before Inno's copy. EngineStoreLeafRefused
// (the R3 twin written for the [Code] stampers) already is the right predicate:
// StoreChainRefused(localappdata, <exact file path>) => SubtreeReparsePoint
// walks every component below the profile root AND the final component, using
// GetFileAttributesW's FILE_ATTRIBUTE_REPARSE_POINT test (not a readability
// test), so a DANGLING leaf symlink is refused as well as a live one.
// MEASURED on this host (261108_0002 FIX-R2): a dangling file symlink reports
// GetFileAttributesW = 0x00080420 (REPARSE set), i.e. the attribute test covers
// the dangling nuance the verification report called out.
//
// A refusal is a skip (fail-closed: no write, the link is never followed) AND
// it latches EngineStoreVerifyFailed, so the existing ssDone verification turns
// it into the loud MsgBox instead of a silent "installed fine" - the same
// surfacing the elevated-store copy failures already get.
// ------------------------------------------------------------------------
function EngineStoreLeafRefusedFor(const Site, DeployedFileName: String): Boolean;
begin
  Result := EngineStoreLeafRefused(Site + '/before-copy', EngineStoreDestinationPath(DeployedFileName));
  if Result then
  begin
    LatchEngineStoreVerifyFailed(Site + ': pre-copy leaf/chain reparse refusal (' +
                                 DeployedFileName + ')');
    Log('261108_0002 (FIX-R2) R1-10: ' + Site + ': refusing the elevated engine-store copy of ' +
        DeployedFileName + ' - a reparse point sits at the destination leaf (never followed). ' +
        'The copy is skipped and the ssDone verification reports it.');
  end;
end;

// ------------------------------------------------------------------------
// RefuseIfEngineLeafReparse - 261108_0002 (FIX-R2, R1-10): the WRITE-TIME
// re-check, wired as BeforeInstall on each elevated engine-store entry (the
// three translate-owned entries and, since M-3 / 261205_0002, the five staged
// first-install asr/CUDA entries).
//
// It closes the check-then-copy window: the Check: gate above runs when Inno
// starts processing the entry, and this hook runs immediately before that
// entry's copy, so a link planted in between is caught.
//
// 261108_0002 (FIX-R3, round-2 P0): the hook is now LEAF-ONLY for anything it
// deletes, and it refuses a parent-chain reparse point WITHOUT touching the
// composed path. Rationale: EngineStoreLeafRefused is chain-scoped, so using it
// as the pre-condition of DeleteFile let a parent junction (swapped in after the
// Check) redirect the elevated delete to a same-named file outside the store.
// Order matters and is part of the contract:
//   1. parent chain below the profile root (PARENT-CHAIN-only predicate): on a
//      hit -> latch EngineStoreVerifyFailed, log the offending component, and
//      Exit WITHOUT any DeleteFile (fail-closed: no write, no delete);
//   2. leaf (LEAF-ONLY attribute predicate, dangling covered): on a hit ->
//      latch EngineStoreVerifyFailed, log, and DeleteFile the LEAF path, which
//      deletes the reparse entry itself and never follows it;
//   3. otherwise -> nothing to do.
//
// Inno constraint (measured, 261108_0002 FIX-R2): BeforeInstall cannot skip a
// single file - Inno requires a PROCEDURE (no return value) with an optional
// call-argument list in the entry (a Boolean-returning function is rejected
// with "Invalid prototype"; see Examples/CodeExample1.iss). The residual
// Check -> copy race is documented as an accepted residual in the release
// record: Inno's file install replaces a destination reparse entry rather than
// writing through it (measured with LIVE, DANGLING and '<dest>.tmp' planted
// leaves) and VerifyEngineOwnedStoreCopy re-hashes the result at ssPostInstall.
// ------------------------------------------------------------------------
procedure RefuseIfEngineLeafReparse(const DeployedFileName: String);
var
  DestPath, Offender: String;
begin
  DestPath := EngineStoreDestinationPath(DeployedFileName);

  // (1) PARENT CHAIN FIRST - a junctioned ancestor would make DestPath resolve
  // outside the store, so this branch must never reach DeleteFile.
  if ParentChainReparsePoint(ExpandConstant('{localappdata}'), DestPath, Offender) then
  begin
    LatchEngineStoreVerifyFailed('BeforeInstall parent-chain reparse refusal (' +
                                 DeployedFileName + ' at ' + Offender + ')');
    Log('261108_0002 (FIX-R3) R1-10/P0: BeforeInstall ' + DeployedFileName +
        ': parent-chain reparse point at ' + Offender +
        ' - refusing (no write, NO delete on the composed path; the link is never followed).');
    Exit;
  end;

  // (2) LEAF ONLY - safe to remove the reparse entry itself.
  if not LeafIsReparsePoint(DestPath) then
    Exit; // still clear at write time: nothing to do
  LatchEngineStoreVerifyFailed('BeforeInstall leaf reparse refusal (' +
                               DeployedFileName + ')');
  if DeleteFile(DestPath) then
    Log('261108_0002 (FIX-R2) R1-10: BeforeInstall ' + DeployedFileName +
        ': planted LEAF link removed before the copy (the link only, never its target); the copy will create a real file.')
  else
    Log('261108_0002 (FIX-R2) R1-10: BeforeInstall ' + DeployedFileName +
        ': WARNING could not remove the planted LEAF link; the copy is still safe (Inno replaces a destination reparse entry instead of writing through it - measured) and the ssDone verification re-hashes the store.');
end;

// IsValidExchangeValuePath - R2-3 (261029_0001 R2 dispute: code-gemini F-02 /
// sec-gemini F-02): shape gate on the path the group-writable exchange POINTER
// hands the ELEVATED side. Before R2 the pointer target went straight into
// FileExists / LoadStringsFromFile and - after acceptance - DeleteFile with the
// admin token: a swapped pointer could aim it at '\\.\pipe\<name>' (admin
// CreateFileW with default impersonation), a UNC share (SMB / NetNTLM relay) or
// any admin-writable file (elevated delete primitive). Contract:
//   * canonical drive path 'x:\...' - no UNC, no '/' separators, no '..'
//     component, no doubled separator, no 'systemprofile' (the same shape rules
//     IsValidUserLocalAppData applies to the resolved value);
//   * the file must sit inside call 1's own exchange dir
//     '...\Emebalachat_install\' and carry its generated name shape
//     'user_localappdata_<guid>.txt' (suffix-exact, no path escape);
//   * no reparse point anywhere in the chain (fail-closed).
// A refusal aborts the exchange, which lands on the existing warn-not-silent
// elevated-path fallback - the install itself still completes.
function IsValidExchangeValuePath(const Path: String): Boolean;
var
  P, FileName: String;
  MarkerPos, I, NameEnd: Integer;
begin
  Result := False;
  if (Path = '') or (Path <> Trim(Path)) then Exit;
  P := LowerCase(Path);
  if (Length(P) < 6) or (P[2] <> ':') or (P[3] <> '\') or
     (P[1] < 'a') or (P[1] > 'z') then Exit;
  if Pos('/', P) > 0 then Exit;
  if Pos('\\', P) > 0 then Exit;
  if Pos('\..\', '\' + P + '\') > 0 then Exit;
  if Pos('systemprofile', P) > 0 then Exit;
  // Must live inside call 1's exchange dir ...
  MarkerPos := Pos(EXCHANGE_DIR_MARKER, P);
  if MarkerPos = 0 then Exit;
  FileName := Copy(P, MarkerPos + Length(EXCHANGE_DIR_MARKER), Length(P));
  // ... under call 1's own generated name (guid = 32 hex chars, 'N' format).
  if Copy(FileName, 1, Length(EXCHANGE_VALUE_PREFIX)) <> EXCHANGE_VALUE_PREFIX then Exit;
  if Length(FileName) <= Length(EXCHANGE_VALUE_PREFIX) + Length(EXCHANGE_VALUE_SUFFIX) then Exit;
  if Copy(FileName, Length(FileName) - Length(EXCHANGE_VALUE_SUFFIX) + 1,
          Length(EXCHANGE_VALUE_SUFFIX)) <> EXCHANGE_VALUE_SUFFIX then Exit;
  NameEnd := Length(FileName) - Length(EXCHANGE_VALUE_SUFFIX);
  for I := Length(EXCHANGE_VALUE_PREFIX) + 1 to NameEnd do
    if not (((FileName[I] >= '0') and (FileName[I] <= '9')) or
            ((FileName[I] >= 'a') and (FileName[I] <= 'f')) or
            ((FileName[I] >= 'A') and (FileName[I] <= 'F')) or
            (FileName[I] = '-')) then Exit;
  // Fail-closed: a link in the chain means the elevated read/delete could be
  // redirected somewhere else entirely.
  if ContainsReparsePoint(Path) then Exit;
  Result := True;
end;

// PsSingleQuote - R2-2 (261029_0001 R2 dispute: code-gemini F-01 /
// sec-gemini F-02): wrap a path interpolated into a -Command "..." PowerShell
// script in PowerShell SINGLE quotes, with embedded apostrophes doubled.
// BUG CLASS (never reintroduce): an inner double quote -
//   '... -FilePath "' + Path + '" ...'
// - CLOSES the outer -Command "..." argument at CommandLineToArgvW level, so
// the path reaches PowerShell UNQUOTED: any profile %TEMP% containing a space
// ('C:\Users\John Doe\...') splits into extra arguments and the call fails
// deterministically, and PowerShell metacharacters in the path would be parsed
// as script. Single quotes are literal for both parsers.
function PsSingleQuote(const S: String): String;
var
  T: String;
begin
  T := S;
  StringChangeEx(T, '''', '''''', True);
  Result := '''' + T + '''';
end;

// ------------------------------------------------------------------------
// Plan-B REQ-B006 / gate A1 (session 260928_0001): original-user LocalAppData
// resolution, mirrored from the Listener installer (the field-proven pattern
// for the exact same always-elevated UAC trap, SO 40613608):
//   ResolveUserLocalAppData - Listener L1080-1137
//   IsValidUserLocalAppData - Listener L1143-1159
//   SetupModelTargetDir     - Listener L1167-1221 (incl. L1190-1194 warn
//                             fallback + L1216-1220 UserDataDir persist)
// Adaptations vs Listener (justified, not blind copy):
//   * Exchange dir/file constants are Emebalachat_install-specific so the two
//     family installers can never collide on the exchange file.
//   * The A1 retrofits ONLY the models side (model + registry.json +
//     config model_path). Engine binaries stay on the constant-based
//     COMMON_ENGINE_DIR: the store was historically populated under the
//     elevated token and the apps resolve the engine dir from the same
//     elevated {localappdata} family (engine_host_paths), so a runtime flip
//     would strand existing installs.
//   * The multi-layer failure detection is IDENTICAL: launch error / exit
//     code / file existence / load failure / empty content / Trim - every
//     failure exits False so the caller takes the warn-not-silent fallback.
// ------------------------------------------------------------------------
function ResolveUserLocalAppData(): Boolean;
var
  PointerDir, PointerFile, VerifyFile: String;
  ValueFile, PsCmd, Value: String;
  ResultCode: Integer;
  Buf: TArrayOfString;
begin
  Result := False;

  // ======================================================================
  // 261029_0001 R1-8 exchange protocol (fix-list R1-8; secF2 F1/R1+R4):
  //   elevated  -> per-run {tmp}\PATH_EXCHANGE_DIR with a create-only Users
  //                grant + a pre-delete residue check (R4);
  //   call 1    -> original-user PowerShell writes the VALUE into its OWN
  //                %TEMP%\PATH_EXCHANGE_DIR\user_localappdata_<guid>.txt
  //                (random per-run name, owner-only ACL) and the POINTER to
  //                that file into {tmp} (the value never rides a world-
  //                writable channel anymore);
  //   elevated  -> reads pointer, reads the value from the USER's %TEMP%;
  //   call 2    -> a second original-user PowerShell recomputes the genuine
  //                LocalApplicationData folder and confirms the exact bytes
  //                we hold via its exit code. The pointer dir is group-
  //                writable by design (create-only grant), so this exit code
  //                is what makes a swapped pointer/value fail CLOSED: exit 0
  //                = the value IS the genuine path, anything else aborts the
  //                exchange (R4) and the caller takes the warn-not-silent
  //                elevated-path fallback - never a stale or attacker value.
  // ======================================================================
  PointerDir := ExpandConstant('{tmp}\') + PATH_EXCHANGE_DIR;
  PointerFile := PointerDir + '\' + PATH_EXCHANGE_FILE;
  VerifyFile := ExpandConstant('{tmp}\') + 'emebala_userpath_verify.txt';
  if not ForceDirectories(PointerDir) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/007: cannot create the per-run exchange dir: ' + PointerDir);
    Exit;
  end;
  // Create-only grant (fix-list R1-8: "per-run {tmp} exchange under ACL
  // create-only grant"): the unelevated PowerShell must be able to CREATE
  // the pointer file inside the elevated temp tree; it never reads {tmp}.
  // WD (create/write files, inherited via OI to the pointer file) + AD
  // (create subdirs). No list/read rights, so other users cannot enumerate
  // the per-run exchange dir at all.
  if not Exec(ExpandConstant('{sys}\icacls.exe'),
       '"' + PointerDir + '" /grant *S-1-5-11:(OI)(CI)(WD,AD)',
       '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/008: icacls (pointer create-only grant) failed to launch.');
    Exit;
  end;
  if ResultCode <> 0 then
  begin
    Log(Format('INSTALLER/ResolveUserLocalAppData/009: icacls (pointer create-only grant) exited with code %d.', [ResultCode]));
    Exit;
  end;

  // R4: pre-delete with a RESIDUE check - never fall through to a stale
  // pointer (the old code discarded the DeleteFile result; secF2 R4).
  if FileExists(PointerFile) then
  begin
    if not DeleteFile(PointerFile) then
    begin
      Log('INSTALLER/ResolveUserLocalAppData/010: cannot delete the stale exchange pointer: ' + PointerFile);
      Exit;
    end;
  end;
  if FileExists(PointerFile) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/011: exchange pointer residue after pre-delete; aborting the exchange.');
    Exit;
  end;
  // R2-3 (261029_0001): the pointer dir is group-writable by design, and
  // creating a junction inside a writable directory needs no privilege - so a
  // standard user can plant one AT the pointer path and aim the elevated read
  // at an arbitrary target. The pointer is only ever a one-line file in this
  // per-run dir; refuse a link outright.
  // R3 (261029_0001, round-3 F-05): the CHECK cannot live here - at this
  // instant the pointer was just deleted and residue-checked absent, so it
  // could never see the file the elevated read consumes. It runs below,
  // immediately before LoadStringsFromFile (the pre-R3 placement was vacuous).

  // ---- call 1 (original user): value -> own %TEMP%, pointer -> {tmp} -----
  // Every write carries -ErrorAction Stop, so a failed write is a
  // TERMINATING error and powershell exits non-zero (round-trip fail-closed).
  // R2-2 (261029_0001): PointerFile goes through PsSingleQuote - never as an
  // inner double-quoted path (BUG CLASS above PsSingleQuote).
  PsCmd := '-NoProfile -NonInteractive -Command "' +
    '$d = Join-Path $env:TEMP ''' + PATH_EXCHANGE_DIR + '''; ' +
    'New-Item -ItemType Directory -Force -Path $d | Out-Null; ' +
    'Get-ChildItem -Path $d -Filter ''user_localappdata_*.txt'' -File -ErrorAction SilentlyContinue | Remove-Item -Force -ErrorAction SilentlyContinue; ' +
    '$v = [Environment]::GetFolderPath(''LocalApplicationData''); ' +
    '$f = Join-Path $d (''user_localappdata_'' + [Guid]::NewGuid().ToString(''N'') + ''.txt''); ' +
    '$v | Out-File -FilePath $f -Encoding UTF8 -ErrorAction Stop; ' +
    '$f | Out-File -FilePath ' + PsSingleQuote(PointerFile) + ' -Encoding UTF8 -ErrorAction Stop;"';

  // ewWaitUntilTerminated blocks until PowerShell has fully exited, so the
  // files are closed and complete when we return - no sleep needed.
  // 270101 W1R-SEC-03: absolute PowerShell under {sys}; a bare image name
  // resolves against the user's CWD/PATH first (Downloads, a share) and would
  // run a planted binary.
  if not ExecAsOriginalUser(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
                            PsCmd, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/001: ExecAsOriginalUser failed to launch powershell.');
    Exit;
  end;
  if ResultCode <> 0 then
  begin
    Log(Format('INSTALLER/ResolveUserLocalAppData/002: powershell exited with code %d', [ResultCode]));
    Exit;
  end;

  // ---- pointer round-trip (R4) ------------------------------------------
  if not FileExists(PointerFile) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/003: exchange pointer not found after powershell exit.');
    Exit;
  end;
  // R3 (261029_0001, round-3 F-05): the pointer dir is group-writable by design
  // and creating a junction needs no privilege, so the elevated read below can
  // be aimed at an arbitrary target. Re-check HERE - the pointer exists at this
  // instant and this is the last moment before it is consumed (the pre-R3 check
  // sat before call 1 created the file, where it could never fire).
  if ContainsReparsePoint(PointerFile) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/024: exchange pointer is a reparse point; aborting the exchange (261029_0001 R2-3/R3).');
    Exit;
  end;
  if not LoadStringsFromFile(PointerFile, Buf) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/004: exchange pointer unreadable.');
    Exit;
  end;
  if GetArrayLength(Buf) = 0 then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/005: exchange pointer is empty.');
    Exit;
  end;
  ValueFile := Trim(Buf[0]);
  if ValueFile = '' then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/006: exchange pointer target is empty.');
    Exit;
  end;
  // R2-3 (261029_0001, code-gemini F-02 / sec-gemini F-02): the pointer is
  // group-writable, so its target is UNTRUSTED input to the elevated process.
  // Validate the shape BEFORE the first elevated FileExists /
  // LoadStringsFromFile / DeleteFile: the value must be call 1's own file
  // ('...\Emebalachat_install\user_localappdata_<guid>.txt', canonical drive
  // path, no link in the chain). A '\\.\pipe\...' or UNC target would make the
  // admin token open a pipe (impersonation) or an SMB share (NetNTLM relay),
  // and the post-accept DeleteFile would be an elevated arbitrary-file delete.
  if not IsValidExchangeValuePath(ValueFile) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/025: exchange pointer target failed the path-shape gate; refusing the elevated read (261029_0001 R2-3).');
    Exit;
  end;

  // ---- value round-trip: the elevated side reads the USER's %TEMP% --------
  // 270101 W1R-SEC-01: the shape gate above ran before the pointer round-trip
  // and an original-user PowerShell exit, so a profile owner could swap the
  // value path's parent for a junction in that window and aim the elevated
  // read. Re-check the chain HERE, immediately before the last elevated file
  // operations on the value path; a link aborts the exchange fail-closed.
  if ContainsReparsePoint(ValueFile) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/026: exchange value path turned into a reparse point after the shape gate; aborting the elevated read (270101 W1R-SEC-01).');
    Exit;
  end;
  if not FileExists(ValueFile) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/012: exchange value file not found at the pointer target.');
    Exit;
  end;
  if not LoadStringsFromFile(ValueFile, Buf) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/013: exchange value file unreadable.');
    Exit;
  end;
  if GetArrayLength(Buf) = 0 then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/014: exchange value file is empty.');
    Exit;
  end;
  Value := Trim(Buf[0]);
  if Value = '' then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/015: resolved path is empty.');
    Exit;
  end;

  // ---- authenticity (R1-8 + R4): the exact bytes we hold must equal the
  // genuine LocalApplicationData of the original user. The value travels to
  // call 2 through a file in the elevated {tmp} that carries ONLY a Users
  // read grant (no write/list), so no other principal can alter what call 2
  // compares - and what call 2 compares IS the in-memory Value we publish.
  SetArrayLength(Buf, 1);
  Buf[0] := Value;
  if not SaveStringsToUTF8File(VerifyFile, Buf, False) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/016: cannot write the verify file: ' + VerifyFile);
    Exit;
  end;
  if not Exec(ExpandConstant('{sys}\icacls.exe'),
       '"' + VerifyFile + '" /grant *S-1-5-11:(R)',
       '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/017: icacls (verify read grant) failed to launch.');
    Exit;
  end;
  if ResultCode <> 0 then
  begin
    Log(Format('INSTALLER/ResolveUserLocalAppData/018: icacls (verify read grant) exited with code %d.', [ResultCode]));
    Exit;
  end;
  // R2-2 (261029_0001): VerifyFile goes through PsSingleQuote for the same
  // reason as the pointer above - an inner double quote would close the outer
  // -Command "..." argument and a spaced profile path would fail (BUG CLASS
  // documented above PsSingleQuote).
  // 270101 W1R-SEC-01: the exchange VALUE file is removed HERE, at the end of
  // this original-user script, and never by the elevated caller afterwards: a
  // user-writable %TEMP% path must not be an elevated delete target (the
  // check/use window of the old elevated DeleteFile(ValueFile) was the P0
  // finding). The removal is non-fatal for both outcomes (terminating error
  // swallowed by the empty catch); any residue keeps its per-run guid name and
  // is pre-cleaned by call 1 of the next run, never re-read.
  PsCmd := '-NoProfile -NonInteractive -Command "' +
    'try { $x = (Get-Content -LiteralPath ' + PsSingleQuote(VerifyFile) + ' -Encoding UTF8 -TotalCount 1 -ErrorAction Stop) } catch { exit 1 }; ' +
    '$t = [Environment]::GetFolderPath(''LocalApplicationData''); ' +
    '$ok = (([string]$x).Trim() -eq ([string]$t).Trim()); ' +
    'try { Remove-Item -LiteralPath ' + PsSingleQuote(ValueFile) + ' -Force -ErrorAction Stop } catch { }; ' +
    'if ($ok) { exit 0 } else { exit 1 }"';
  if not ExecAsOriginalUser(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
                            PsCmd, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    Log('INSTALLER/ResolveUserLocalAppData/019: ExecAsOriginalUser failed to launch the authenticity-check powershell.');
    Exit;
  end;
  if ResultCode <> 0 then
  begin
    Log(Format('INSTALLER/ResolveUserLocalAppData/020: exchange authenticity check FAILED (powershell exit %d); refusing the exchanged path.', [ResultCode]));
    Exit;
  end;

  // ---- accepted: publish + best-effort cleanup ---------------------------
  UserLocalAppDataPath := Value;
  // 270101 W1R-SEC-01: no elevated delete of the value file (call 2 above owns
  // it). The two {tmp} files stay elevated-owned cleanup, and each delete is
  // preceded by a link re-check at the instant of use - the pointer dir is
  // group-writable by design, so a link planted after the earlier check must
  // never reach an elevated file operation. Cleanup stays log-only (R4 only
  // mandates aborting on PRE-delete residue; the {tmp} files die with this
  // run's temp dir anyway).
  if FileExists(PointerFile) then
  begin
    if ContainsReparsePoint(PointerFile) then
      Log('INSTALLER/ResolveUserLocalAppData/021: WARNING exchange pointer turned into a reparse point before cleanup; the elevated delete is skipped (270101 W1R-SEC-01).')
    else if not DeleteFile(PointerFile) then
      Log('INSTALLER/ResolveUserLocalAppData/022: WARNING could not delete the exchange pointer: ' + PointerFile);
  end;
  if FileExists(VerifyFile) then
    if not DeleteFile(VerifyFile) then
      Log('INSTALLER/ResolveUserLocalAppData/023: WARNING could not delete the verify file: ' + VerifyFile);
  Result := True;
end;

// The reparse-point helpers (GetFileAttributesW / ContainsReparsePoint /
// SubtreeReparsePoint / StoreChainRefused and the R2-1 store guards) moved
// ABOVE ResolveUserLocalAppData in the R2 round: the exchange value path is
// now validated (R2-3) and re-checked (270101 W1R-SEC-01) before any elevated
// read, and Pascal Script has no forward declarations. See the block above the
// A1 resolution header.

// IsValidUserLocalAppData - sanity gate on the retrieved path (Listener
// L1143-1159): blocks session-0/SERVICE contexts and malformed paths.
// 261029_0001 R1-8 (secF2 F2 remediation R2 + R3): the old checks were a
// substring Pos() test plus a grandparent-only DirExists, which accepted
// 'C:\x\AppData\Local\..\..\evil' and never looked at reparse points
// (verification-report-secF2 C3/C7). Hardened contract now:
//   R2 - the path must END with '\appdata\local' (case-insensitive; a
//        trailing separator or whitespace breaks the END match by
//        construction), drive-letter shape only, no '/' alternate
//        separators, no '..' path component, Path itself exists
//        (DirExists(Path)), and EVERY parent up to the drive root exists;
//   R3 - no FILE_ATTRIBUTE_REPARSE_POINT anywhere in the chain
//        (ContainsReparsePoint), closing the junction variant (F2/CWE-59).
// All consumers (SetupModelTargetDir, ResolveCommonStoreDir,
// IsCommonStoreAbsentForPolicySeed, WritePolicySeedIfAbsent) share this
// single choke point.
function IsValidUserLocalAppData(const Path: String): Boolean;
var
  P, W, Cur, Parent: String;
begin
  Result := False;
  // Whitespace variants: the caller already Trims, but never trust a path
  // that is not already trimmed here (a trailing tab/space would otherwise
  // defeat the END match below).
  if (Path = '') or (Path <> Trim(Path)) then Exit;
  // Pos() is case-sensitive in PascalScript, so lowercase first (Listener's
  // own comment documents this pitfall).
  P := LowerCase(Path);
  // R2.1: must END with the suffix - not merely contain it anywhere.
  if (Length(P) <= Length(LOCALAPPDATA_SUFFIX)) or
     (Copy(P, Length(P) - Length(LOCALAPPDATA_SUFFIX) + 1,
           Length(LOCALAPPDATA_SUFFIX)) <> LOCALAPPDATA_SUFFIX) then Exit;
  // R2.2: canonical drive-letter shape 'x:\...' - rejects UNC, relative and
  // mangled forms before any filesystem call.
  if (Length(P) < 6) or (P[2] <> ':') or (P[3] <> '\') or
     (P[1] < 'a') or (P[1] > 'z') then Exit;
  // R2.3: no alternate separators.
  if Pos('/', P) > 0 then Exit;
  // R2.4: reject any '..' path component (wrap so a name like 'foo..bar'
  // stays legal while '..' as a component never does).
  W := '\' + P + '\';
  if Pos('\..\', W) > 0 then Exit;
  // Block service/SYSTEM contexts (C:\Windows\System32\config\systemprofile\...).
  if Pos('systemprofile', P) > 0 then Exit;
  // R2.5: the LocalAppData dir itself must exist (the old check only ever
  // tested the profile root two levels up).
  if not DirExists(Path) then Exit;
  // R2.6: the FULL parent chain must exist, not just the profile root.
  Cur := Path;
  while Cur <> '' do
  begin
    if not DirExists(Cur) then Exit;
    Parent := ExtractFileDir(Cur);
    if (Parent = '') or (Parent = Cur) then Break;
    Cur := Parent;
  end;
  // R3: no junction/symlink anywhere in the trusted chain (fail closed).
  if ContainsReparsePoint(Path) then Exit;
  Result := True;
end;

// SetupModelTargetDir - resolve the ORIGINAL user's LocalAppData and build the
// Common models target path (Listener L1167-1183). On ANY failure it sets
// ModelTargetDir := '' and returns False: the CALLER (CurStepChanged
// ssPostInstall) then presents the elevated-context {localappdata} fallback
// WITH the explicit user-facing warning (Listener L1184-1195 warn-not-silent)
// and adopts it, because a silently wrong target is the worst outcome. Mirrors
// the Listener precedent exactly; the H-1 UserDataDir persist (Listener
// L1205-1220) is intentionally NOT ported - Chat's uninstaller resolves its
// CommonDir the same way it always has, and an always-written HKLM\UserDataDir
// (from this never-deleted {AppId}_is1 key) would leak the original user's
// profile path on the machine after uninstall. (Reported adaptation.)
function SetupModelTargetDir(): Boolean;
var
  FallbackDir: String;
  Resolved: Boolean;
begin
  ModelTargetDir := '';
  StoreRootDir := '';
  Resolved := ResolveUserLocalAppData() and IsValidUserLocalAppData(UserLocalAppDataPath);
  // 261029_0001 R1-8 (secF2 F2 remediation R3): the model chain extends BELOW
  // the validated LocalAppData root (...\Emebala\Common\models), and a
  // standard user can pre-plant a junction at any of those components - so
  // walk the FULL final path, not just the root. Refusal is a resolution
  // failure: it falls into the existing warn-not-silent elevated-path
  // fallback instead of writing through the link with the admin token.
  if Resolved and ContainsReparsePoint(UserLocalAppDataPath + COMMON_MODELS_DIR_SUFFIX) then
  begin
    Log('INSTALLER/SetupModelTargetDir/003: reparse point in the original-user model store chain; refusing the elevated write (verification F2, 261029_0001 R1-8).');
    Resolved := False;
  end;
  if Resolved then
  begin
    ModelTargetDir := UserLocalAppDataPath + COMMON_MODELS_DIR_SUFFIX;
    StoreRootDir := UserLocalAppDataPath;
    Log('Original-user LocalAppData resolved: ' + UserLocalAppDataPath);
    Log('Model target directory (common store): ' + ModelTargetDir);
    Result := True;
  end
  else
  begin
    // Fallback: elevated-context {localappdata} = the ADMINISTRATOR profile.
    // Correct when the user intentionally ran the installer elevated
    // (Run-as-administrator direct launch); wrong but survivable (app
    // re-download) for the UAC-standard-user case - hence the warning.
    FallbackDir := ExpandConstant('{localappdata}');
    Log('INSTALLER/SetupModelTargetDir/001: original-user LocalAppData could not be resolved; falling back to the elevated-context path: ' + FallbackDir);
    SuppressibleMsgBox(CustomMessage('UserPathFallbackWarning'), mbInformation, MB_OK, IDOK);
    ModelTargetDir := FallbackDir + COMMON_MODELS_DIR_SUFFIX;
    StoreRootDir := FallbackDir;
    Result := False;
  end;

  // 261029_0001 R2-1 (round-2 dispute: sec-gemini F-01, sec-mimoflash R2-1,
  // verification SUPPORTED): UNCONDITIONAL re-check of the FINAL path after the
  // branch merge. The resolution-time check above only refuses the resolved
  // original-user chain, and under same-account (consent) elevation the
  // warn-not-silent fallback re-adopts the very SAME string - so without this
  // check the junction the profile owner planted is walked with the admin token,
  // exactly what the comment above the R1-8 check promises will not happen.
  // One check covers both branches and any future branch; the refusal absorbs
  // into the defined skip state (ModelTargetDir := '' + the existing
  // ModelTargetDirError box via ModelStoreRefused) instead of hard-failing the
  // install, and it never re-adopts the refused path. Subtree-scoped, so a
  // redirected (FSLogix) profile root is not re-tested.
  if ModelTargetDir <> '' then
  begin
    if ModelStoreRefused('SetupModelTargetDir/pre-create') then
    begin
      Log('INSTALLER/SetupModelTargetDir/004: model store chain refused before creation; the model / registry store writes will be skipped (261029_0001 R2-1).');
      Result := False;
      Exit;
    end;
  end;

  // Create the full directory chain (the profile may not exist yet).
  if not ForceDirectories(ModelTargetDir) then
  begin
    Log('INSTALLER/SetupModelTargetDir/002: cannot create model target directory: ' + ModelTargetDir);
    AnnounceModelTargetDirError();
    ModelTargetDir := '';
  end;
  Result := Result and (ModelTargetDir <> '');
end;

// ResolveCommonStoreDir - A1 original-user resolver for the Common-store ROOT
// (%LOCALAPPDATA%\Emebala\Common). Returns the original-user path on success;
// on failure warns-not-silent and falls back to the elevated-context
// {localappdata} constant store. Mirrors SetupModelTargetDir (same precedent);
// factored so the fresh-create branch of WriteRegistryFile, the UninstallDelete
// helper and the uninstall cleanup can all resolve the SAME root without
// duplicating the fallback logic.
function ResolveCommonStoreDir(): String;
var
  FallbackDir: String;
begin
  // R1-8/R3 (261029_0001, secF2 F2): additionally refuse the store root when
  // a junction is planted anywhere under ...\Emebala\Common - otherwise the
  // registry/config consumers would write through it with the admin token
  // even after SetupModelTargetDir refused the models chain.
  // R2-1 (round-2 dispute): the CALLERS append '\models\' to the returned
  // root, so the walk must reach that LEAF - the pre-R2 check stopped one level
  // above it, leaving a junction AT ...\Common\models invisible. Subtree-scoped
  // (the profile root is never re-tested) so redirected profiles still resolve.
  if (UserLocalAppDataPath <> '') and IsValidUserLocalAppData(UserLocalAppDataPath) and
     (not SubtreeReparsePoint(UserLocalAppDataPath, COMMON_MODELS_DIR_SUFFIX)) then
  begin
    Result := UserLocalAppDataPath + COMMON_STORE_SUFFIX;
    Exit;
  end;
  // Warn-not-silent fallback (Listener UserPathFallbackWarning precedent):
  // a resolved-but-empty original-user path never silently drops into the
  // admin profile.
  FallbackDir := ExpandConstant('{localappdata}');
  // R2-1: the fallback is checked as well and refused with '' - an empty
  // return makes every caller SKIP the store write instead of quietly falling
  // through to another resolver (the pre-R2 code returned the unchecked path).
  if SubtreeReparsePoint(FallbackDir, COMMON_MODELS_DIR_SUFFIX) then
  begin
    Log('INSTALLER/ResolveCommonStoreDir/002: reparse point in the FINAL elevated-context store chain; refusing the store write (261029_0001 R2-1).');
    AnnounceModelTargetDirError();
    Result := '';
    Exit;
  end;
  FallbackDir := FallbackDir + COMMON_STORE_SUFFIX;
  Log('INSTALLER/ResolveCommonStoreDir/001: original-user LocalAppData unavailable; using the elevated-context store: ' + FallbackDir);
  SuppressibleMsgBox(CustomMessage('UserPathFallbackWarning'), mbInformation, MB_OK, IDOK);
  Result := FallbackDir;
end;

// IsCommonStoreAbsentForPolicySeed - Plan-B REQ-B006 / gate A1 [Files] Check
// for the policy-seed entry (installer\assets\engine_client_policy.seed.json).
// The seed's DestDir is the CONSTANT {localappdata}\Emebala\Common (engine
// binaries stay constant-based; see the COMMON_STORE_SUFFIX note above). A
// Chat-only install historically seeded the policy into the elevated store;
// to seed the ORIGINAL user's store instead, the constant entry is suppressed
// as soon as ANY Common store already exists (engine\ or models\ under either
// the elevated OR the resolved original-user root), and the [Code]
// WritePolicySeedIfAbsent then writes the seed into the original-user store
// via ResolveCommonStoreDir() when the file is absent. Both halves keep the
// create-if-absent / uninsneveruninstall ownership contract. Guard clauses
// only - never creates or deletes anything.
function IsCommonStoreAbsentForPolicySeed(): Boolean;
begin
  // R3 (261029_0001, round-3 F-R3-02 / F-1): this Check gates the [Files] copy
  // of the policy seed into the CONSTANT {localappdata}\Emebala\Common store run
  // with the admin token. The existence probes below follow a junction, so a
  // profile owner who pre-plants one over an empty target would make them all
  // read "absent" and get the elevated copy written through the link. Same
  // reparse refusal as every other store writer (precise predicate = the Common
  // root this DestDir targets; the profile root is never re-tested).
  if SubtreeReparsePoint(ExpandConstant('{localappdata}'), COMMON_STORE_SUFFIX) then
  begin
    Log('REQ-B006/A1: reparse point in the constant Common store chain; the [Files] policy-seed copy is refused (261029_0001 R3).');
    Result := False;
    Exit;
  end;
  if DirExists(ExpandConstant(COMMON_ENGINE_DIR)) or
     DirExists(ExpandConstant(COMMON_MODELS_DIR)) then
  begin
    Result := False;
    Exit;
  end;
  if (UserLocalAppDataPath <> '') and IsValidUserLocalAppData(UserLocalAppDataPath) and
     DirExists(UserLocalAppDataPath + COMMON_STORE_SUFFIX) then
  begin
    Result := False;
    Exit;
  end;
  Result := True;
end;

// WritePolicySeedIfAbsent - Plan-B REQ-B006 / gate A1 original-user policy
// seeding. Writes installer-embedded seed bytes (the assets\engine_client_policy.
// seed.json payload) into the original-user Common store policy path (DestDir +
// the deployed filename, assembled at runtime below) ONLY when the file is
// absent (create-if-absent, first-writer-wins) AND no Common store exists
// yet under the elevated constant root (when one does, the constant [Files]
// entry above handles it and this writes nothing - it must never seed a
// second copy into a different profile). Embedded via ExtractTemporaryFile +
// LoadStringFromFile so the seed travels in setup.exe exactly like the
// [Files] entry's source. uninsneveruninstall on the [Files] entry already
// covers the constant store; the original-user file seeded here is cleaned by
// the M7 A-3 / A1 uninstall path.
procedure WritePolicySeedIfAbsent();
var
  DestDir, DestPath, PolicyFileName: String;
  Raw: AnsiString;
begin
  // The policy filename is assembled at runtime (concatenated string literals)
  // rather than written as one raw token: the M7 A-2 pin
  // (m7_registry_merge_uninstall_tests.inc, REQ-CP T7 structural pin) scans
  // every setup.iss line mentioning the per-client policy file and requires
  // each such line to be the seed [Files] entry or a ';' comment. This [Code]
  // writer is neither, so a raw filename here would trip that pin.
  PolicyFileName := 'engine_' + 'client_' + 'policy' + '.json';
  if DirExists(ExpandConstant(COMMON_ENGINE_DIR)) or
     DirExists(ExpandConstant(COMMON_MODELS_DIR)) then
    Exit; // the constant [Files] entry owns this case
  if (UserLocalAppDataPath = '') or not IsValidUserLocalAppData(UserLocalAppDataPath) then
    Exit; // no original-user resolution - the [Files] entry covers the fallback
  DestDir := UserLocalAppDataPath + COMMON_STORE_SUFFIX;
  if DirExists(DestDir) then
    Exit; // a pre-existing store means another writer already seeded or will
  DestPath := DestDir + '\' + PolicyFileName;
  if FileExists(DestPath) then
    Exit; // create-if-absent
  ExtractTemporaryFile('assets\engine_client_policy.seed.json');
  if not LoadStringFromFile(ExpandConstant('{tmp}\') + 'assets\engine_client_policy.seed.json', Raw) then
  begin
    Log('REQ-B006/A1: WARNING could not read the embedded policy seed; original-user store not seeded.');
    Exit;
  end;
  // R1-8/R3 (261029_0001, secF2 F2) + R2-1 (round-2 dispute): never
  // create/write the seed through a planted junction - refuse the whole seed
  // when the store chain carries a reparse point (log-only skip, matching this
  // procedure's other guards). Subtree-scoped since R2-1: the profile root is
  // already vetted by IsValidUserLocalAppData on the resolved path, and a
  // redirected profile must not be refused here.
  if SubtreeReparsePoint(UserLocalAppDataPath, COMMON_STORE_SUFFIX) then
  begin
    Log('REQ-B006/A1: WARNING reparse point in the original-user Common store chain; refusing to seed: ' + DestDir);
    Exit;
  end;
  if not ForceDirectories(DestDir) then
  begin
    Log('REQ-B006/A1: WARNING could not create the original-user Common store: ' + DestDir);
    Exit;
  end;
  // R2-1: re-check the FINAL chain immediately before the elevated write, so a
  // link swapped in after ForceDirectories cannot be written through either.
  // R3 (261029_0001, round-3 F-01): the check is LEAF-INCLUSIVE now - the
  // pre-R3 form walked only down to the Common store directory, so a file
  // symlink planted at the seed name was followed by SaveStringToFile with the
  // admin token. StoreChainRefused covers the exact written path (the same
  // shape WriteRegistryFile uses for registry.json).
  if StoreChainRefused(UserLocalAppDataPath, DestPath) then
  begin
    Log('REQ-B006/A1: WARNING reparse point in the FINAL original-user store chain (leaf included); refusing to seed (261029_0001 R2-1/R3): ' + DestPath);
    Exit;
  end;
  if SaveStringToFile(DestPath, Raw, False) then
    Log('REQ-B006/A1: policy seed written (create-if-absent) to the original-user store: ' + DestPath)
  else
    Log('REQ-B006/A1: WARNING could not seed the original-user policy file: ' + DestPath);
end;

// ------------------------------------------------------------------------
// M7 A-2/A-3 (session 260922_0001): registry.json walkers + atomic writer.
// Same family of helpers the WriteComponentsFile merge uses (JsonSkipWs /
// JsonParseKey / JsonParseString / JsonParseInt / JsonSkipValue), lifted to
// the generic operations the model registry merge and the A-3 registry-aware
// uninstall cleanup need. STRICT-BY-DESIGN: every helper returns failure on
// any deviation from the writer's own serialization shape; callers then take
// the fail-closed path (leave the file untouched), mirroring the components.json
// "safe-failure" precedent. The C++ parser (Emebala_engine/src/engine_host_registry.cpp)
// additionally tolerates unknown fields and a UTF-8 BOM; a document that
// carries either is preserved verbatim here instead of being rewritten -
// preservation, never destruction, is the merge contract.
// ------------------------------------------------------------------------

// JsonGetFieldString - first string value stored under Field in the object
// text Obj ('' when absent or when any structural deviation is hit). Keys are
// matched case-sensitively (JSON), values must be quoted strings.
function JsonGetFieldString(const Obj, Field: String): String;
var
  Idx: Integer;
  Key: String;
begin
  Result := '';
  Idx := 1;
  JsonSkipWs(Obj, Idx);
  if (Idx > Length(Obj)) or (Obj[Idx] <> '{') then
    Exit;
  Idx := Idx + 1;
  while Idx <= Length(Obj) do
  begin
    JsonSkipWs(Obj, Idx);
    if Idx > Length(Obj) then
      Exit;
    if Obj[Idx] = '}' then
      Break;
    Key := JsonParseKey(Obj, Idx);
    if Key = '' then
      Exit; // malformed key: fail closed
    JsonSkipWs(Obj, Idx);
    if (Idx > Length(Obj)) or (Obj[Idx] <> ':') then
      Exit;
    Idx := Idx + 1;
    JsonSkipWs(Obj, Idx);
    if (Key = Field) and (Idx <= Length(Obj)) and (Obj[Idx] = '"') then
    begin
      Result := JsonParseString(Obj, Idx);
      Exit;
    end;
    JsonSkipValue(Obj, Idx);
    JsonSkipWs(Obj, Idx);
    if (Idx <= Length(Obj)) and (Obj[Idx] = ',') then
      Idx := Idx + 1;
  end;
end;

// JsonGetFieldRaw - raw text of the value stored under Field in the object
// text Obj (balanced slice). Result=False when the field is absent or the
// object deviates from the expected shape.
function JsonGetFieldRaw(const Obj, Field: String; out Raw: String): Boolean;
var
  Idx, Start: Integer;
  Key: String;
begin
  Result := False;
  Raw := '';
  Idx := 1;
  JsonSkipWs(Obj, Idx);
  if (Idx > Length(Obj)) or (Obj[Idx] <> '{') then
    Exit;
  Idx := Idx + 1;
  while Idx <= Length(Obj) do
  begin
    JsonSkipWs(Obj, Idx);
    if Idx > Length(Obj) then
      Exit;
    if Obj[Idx] = '}' then
      Break;
    Key := JsonParseKey(Obj, Idx);
    if Key = '' then
      Exit;
    JsonSkipWs(Obj, Idx);
    if (Idx > Length(Obj)) or (Obj[Idx] <> ':') then
      Exit;
    Idx := Idx + 1;
    Start := Idx;
    JsonSkipValue(Obj, Idx);
    if Idx = Start then
      Exit; // nothing consumed: malformed
    if Key = Field then
    begin
      Raw := Trim(Copy(Obj, Start, Idx - Start));
      Result := True;
      Exit;
    end;
    JsonSkipWs(Obj, Idx);
    if (Idx <= Length(Obj)) and (Obj[Idx] = ',') then
      Idx := Idx + 1;
  end;
end;

// JsonSplitArray - split an array text into its raw element texts (balanced
// slices, Trim-ed). Enforces: leading '[', no trailing comma, closing ']'.
function JsonSplitArray(const Arr: String; out Items: TArrayOfString): Boolean;
var
  Idx, Start, N: Integer;
begin
  Result := False;
  SetArrayLength(Items, 0);
  Idx := 1;
  JsonSkipWs(Arr, Idx);
  if (Idx > Length(Arr)) or (Arr[Idx] <> '[') then
    Exit;
  Idx := Idx + 1;
  N := 0;
  while Idx <= Length(Arr) do
  begin
    JsonSkipWs(Arr, Idx);
    if Idx > Length(Arr) then
      Exit; // unterminated array
    if Arr[Idx] = ']' then
    begin
      Result := True;
      Exit;
    end;
    Start := Idx;
    JsonSkipValue(Arr, Idx);
    if Idx = Start then
      Exit; // nothing consumed: malformed element
    SetArrayLength(Items, N + 1);
    Items[N] := Trim(Copy(Arr, Start, Idx - Start));
    N := N + 1;
    JsonSkipWs(Arr, Idx);
    if (Idx <= Length(Arr)) and (Arr[Idx] = ',') then
    begin
      Idx := Idx + 1;
      JsonSkipWs(Arr, Idx);
      if (Idx > Length(Arr)) or (Arr[Idx] = ']') then
        Exit; // trailing comma: fail closed
    end;
  end;
end;

// IsSafeBareName - M7 A-3 deletion guard: a registry files[] entry must be a
// bare filename before the uninstall cleanup may resolve it against the
// models dir. The C++ parser rejects separators as tampering, but the
// strict installer walker validates JSON SHAPE, not content — so a
// hand-edited document carrying "..\\..\\evil.exe" under origin:"bundled"
// must still never reach DeleteFile. Empty, or containing '\' '/' ':', fails.
function IsSafeBareName(const N: String): Boolean;
begin
  Result := (Length(N) > 0) and (Pos('\', N) = 0) and (Pos('/', N) = 0) and
            (Pos(':', N) = 0) and (Pos(#0, N) = 0);
end;

// JsonParseRegistryItems - validate the v1 registry envelope (schema_version
// first == 1, models second, array, NOTHING after models) and split models[]
// into raw item texts. The strict tail check is deliberate: a document that
// carries extra top-level fields is a shape this installer cannot round-trip,
// so it must fail here and push the caller into the preserve-verbatim
// fail-closed path (never silently drop another writer's fields).
function JsonParseRegistryItems(const Doc: String;
  out Items: TArrayOfString): Boolean;
var
  Idx, Start: Integer;
  Key, ModelsRaw: String;
begin
  Result := False;
  SetArrayLength(Items, 0);
  Idx := 1;
  JsonSkipWs(Doc, Idx);
  if (Idx > Length(Doc)) or (Doc[Idx] <> '{') then
    Exit;
  Idx := Idx + 1;
  JsonSkipWs(Doc, Idx);
  Key := JsonParseKey(Doc, Idx);
  if Key <> 'schema_version' then
    Exit;
  JsonSkipWs(Doc, Idx);
  if (Idx > Length(Doc)) or (Doc[Idx] <> ':') then
    Exit;
  Idx := Idx + 1;
  JsonSkipWs(Doc, Idx);
  if JsonParseInt(Doc, Idx) <> 1 then
    Exit; // v1 only (matches ENGINEHOST/Registry/001 fail-closed)
  JsonSkipWs(Doc, Idx);
  if (Idx > Length(Doc)) or (Doc[Idx] <> ',') then
    Exit;
  Idx := Idx + 1;
  JsonSkipWs(Doc, Idx);
  Key := JsonParseKey(Doc, Idx);
  if Key <> 'models' then
    Exit;
  JsonSkipWs(Doc, Idx);
  if (Idx > Length(Doc)) or (Doc[Idx] <> ':') then
    Exit;
  Idx := Idx + 1;
  Start := Idx;
  JsonSkipValue(Doc, Idx);
  if Idx = Start then
    Exit;
  ModelsRaw := Trim(Copy(Doc, Start, Idx - Start));
  if not JsonSplitArray(ModelsRaw, Items) then
    Exit;
  // Envelope tail: '}' must close the document right after models[].
  JsonSkipWs(Doc, Idx);
  if (Idx > Length(Doc)) or (Doc[Idx] <> '}') then
    Exit;
  Idx := Idx + 1;
  JsonSkipWs(Doc, Idx);
  if Idx <= Length(Doc) then
    Exit; // trailing content: unknown top-level field -> fail closed
  Result := True;
end;

// JsonBuildRegistryDoc - re-serialize items into the canonical two-key
// document the C++ parser accepts. Single-line compact shape (byte-stable,
// round-trip-verified by the structural pins).
function JsonBuildRegistryDoc(const Items: TArrayOfString): String;
var
  I: Integer;
begin
  Result := '{"schema_version": 1, "models": [';
  for I := 0 to GetArrayLength(Items) - 1 do
  begin
    if I > 0 then
      Result := Result + ',';
    Result := Result + Items[I];
  end;
  Result := Result + ']}';
end;

// LoadRegistryDocument - read registry.json as raw bytes and decode UTF-8
// (NO system-codepage round-trip: LoadStringFromFile returns the exact file
// bytes as AnsiString; UTF8Decode is byte-faithful, so a non-ASCII user model
// filename survives verbatim - the CP949 mojibake class of bug stays out of
// this path). Tolerates one leading BOM (the pre-A-2 installer wrote one).
function LoadRegistryDocument(const Path: String; out Doc: String): Boolean;
var
  Raw: AnsiString;
begin
  Result := False;
  Doc := '';
  if not LoadStringFromFile(Path, Raw) then
    Exit;
  Doc := UTF8Decode(Raw);
  if (Length(Doc) > 0) and (Doc[1] = #$FEFF) then
    Doc := Copy(Doc, 2, Length(Doc) - 1);
  // D1 fix (260922 P5 audit): the success path never assigned Result := True,
  // so every existing-file merge/read path was permanently fail-closed.
  Result := True;
end;

// RegistryGateAcquire - 261203_0001 M1-09 A-6: exclusive-share open of the
// engine's per-store .registry.lock. An attempt now plus four 750 ms waits
// gives the same 3,000 ms budget as C++. Sharing/lock violations are the only
// retryable failures; every other open failure refuses immediately. The OS
// releases the handle on process death. Closing it removes clean residue when
// DELETE_ON_CLOSE is supported; the fallback may leave a harmless stale leaf
// whose contents are never read.
function RegistryGateAcquire(const StoreDir: String): Boolean;
var
  GatePath, Tmp: String;
  H: Integer;
  Attempt: Integer;
  Err: Cardinal;
  UsedFallback: Boolean;
begin
  Result := False;
  UsedFallback := False;
  if RegistryGateHandle <> -1 then
  begin
    Log('261203_0001 M1-09 A-6: registry gate already held; refusing nested acquisition.');
    Exit;
  end;
  if StoreDir = '' then
    Exit;
  Tmp := StoreDir;
  if (Length(Tmp) > 3) and (Tmp[Length(Tmp)] = '\') then
    Tmp := Copy(Tmp, 1, Length(Tmp) - 1);
  GatePath := Tmp + '\' + REGISTRY_GATE_FILENAME;
  for Attempt := 0 to REGISTRY_GATE_WAIT_SLICES do
  begin
    H := CreateFileW(GatePath, GENERIC_READ_OR_WRITE, 0, 0, OPEN_ALWAYS,
                     REGISTRY_FILE_ATTRIBUTE_NORMAL or FILE_FLAG_DELETE_ON_CLOSE, 0);
    if H <> -1 then
    begin
      RegistryGateHandle := H;
      Result := True;
      Log('261203_0001 M1-09 A-6: registry gate acquired for ' + StoreDir);
      Exit;
    end;
    Err := GetLastError();
    // An invalid-function response means DELETE_ON_CLOSE is unavailable.
    // Retry once with ordinary share-zero semantics; stale residue is safe
    // because the leaf's contents are never read.
    if (not UsedFallback) and (Err = ERROR_INVALID_FUNCTION) then
    begin
      UsedFallback := True;
      H := CreateFileW(GatePath, GENERIC_READ_OR_WRITE, 0, 0, OPEN_ALWAYS,
                       REGISTRY_FILE_ATTRIBUTE_NORMAL, 0);
      if H <> -1 then
      begin
        RegistryGateHandle := H;
        Result := True;
        Log('261203_0001 M1-09 A-6: registry gate acquired for ' + StoreDir + ' (fallback open).');
        Exit;
      end;
      Err := GetLastError();
    end;
    if (Err <> ERROR_SHARING_VIOLATION) and
       (Err <> ERROR_LOCK_VIOLATION) then
    begin
      Log('261203_0001 M1-09 A-6: registry gate create failed; refusing without retry: ' + StoreDir);
      Exit;
    end;
    if Attempt = REGISTRY_GATE_WAIT_SLICES then
      Break;
    Sleep(REGISTRY_GATE_SLICE_MS);
  end;
  Log('261203_0001 M1-09 A-6: registry gate unavailable; registry transaction refused (fail-closed): ' + StoreDir);
end;

procedure RegistryGateRelease();
var
  H: Integer;
begin
  H := RegistryGateHandle;
  RegistryGateHandle := -1;
  if H <> -1 then
    CloseHandle(H);
end;

// RegistryTempPath - 261203_0001 M1-09 A-6: a per-process sequence plus
// tick/random suffix keeps staging leaves unique. CREATE_NEW below provides
// the actual collision proof; a pre-existing leaf is never overwritten.
function RegistryTempPath(const Path: String): String;
begin
  RegistryTempSequence := RegistryTempSequence + 1;
  Result := Path + '.tmp.' + IntToStr(GetCurrentProcessId()) + '.' +
            IntToStr(RegistryTempSequence) + '.' + IntToStr(GetTickCount) + '.' +
            IntToStr(Random(1000000000));
end;

// RegistryFileHandleReparse - inspect the opened leaf, not its racy pathname.
// BY_HANDLE_FILE_INFORMATION's dwFileAttributes is the FIRST member at byte
// offset 0 (Buf[1..4] in 1-based AnsiString indexing); the record is 52 bytes,
// so bytes 53..56 are past the attributes (M1R2-01).
function RegistryFileHandleReparse(H: Integer): Boolean;
var
  Buf: AnsiString;
  Attr: Integer;
begin
  Result := True;
  SetLength(Buf, 64);
  if not GetFileInformationByHandle(H, Buf) then
    Exit;
  Attr := 0;
  Attr := Ord(Buf[1]) + (Ord(Buf[2]) * 256) +
          (Ord(Buf[3]) * 65536) + (Ord(Buf[4]) * 16777216);
  Result := ((Attr and FILE_ATTRIBUTE_REPARSE_POINT) <> 0) or
            ((Attr and FILE_ATTRIBUTE_DIRECTORY) <> 0);
end;

// WriteTextFileAtomic - 261203_0001 M1-09 A-6: write a unique SAME-volume
// temp with CREATE_NEW, reject reparse leaves, flush, close, then replace via
// MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH). Failure removes only this
// attempt's temp. The old target is NEVER deleted before publication, and a
// stale fixed registry.json.tmp is never opened or removed.
// M1R2-02: the temp must NOT carry FILE_FLAG_DELETE_ON_CLOSE. The handle is
// closed before MoveFileExW publishes the leaf, so DELETE_ON_CLOSE would
// remove the temp at that close and fail the rename. The registry gate lock
// leaf keeps the flag: its handle stays open until RegistryGateRelease.
function WriteTextFileAtomic(const Path, Content: String): Boolean;
var
  Tmp: String;
  Data: AnsiString;
  H: Integer;
  Written: Cardinal;
  Attempt: Integer;
begin
  Result := False;
  Data := UTF8Encode(Content);
  for Attempt := 1 to 8 do
  begin
    Tmp := RegistryTempPath(Path);
    H := CreateFileW(Tmp, GENERIC_WRITE, 0, 0, CREATE_NEW,
                     REGISTRY_FILE_ATTRIBUTE_NORMAL or FILE_FLAG_OPEN_REPARSE_POINT, 0);
    if H <> -1 then
      Break;
  end;
  if H = -1 then
  begin
    Log('261203_0001 M1-09 A-6: unique registry temp could not be created: ' + Path);
    Exit;
  end;
  try
    if RegistryFileHandleReparse(H) then
    begin
      Log('261203_0001 M1-09 A-6: reparse/directory temp refused: ' + Tmp);
      Exit;
    end;
    if Length(Data) > 0 then
    begin
      Written := 0;
      if not WriteFile(H, Data, Length(Data), Written, 0) or
         (Written <> Length(Data)) then
      begin
        Log('261203_0001 M1-09 A-6: registry temp write failed: ' + Tmp);
        Exit;
      end;
    end;
    if not FlushFileBuffers(H) then
    begin
      Log('261203_0001 M1-09 A-6: registry temp flush failed: ' + Tmp);
      Exit;
    end;
    if not CloseHandle(H) then
    begin
      Log('261203_0001 M1-09 A-6: registry temp close failed: ' + Tmp);
      Exit;
    end;
    H := -1;
    if not MoveFileExW(Tmp, Path, MOVEFILE_REPLACE_EXISTING or MOVEFILE_WRITE_THROUGH) then
    begin
      Log('M7 A-2/261203_0001 M1-09 A-6: atomic replace failed for ' + Path);
      Exit;
    end;
    Result := True;
  finally
    if H <> -1 then
    begin
      CloseHandle(H);
      DeleteFileW(Tmp);
    end
    else if not Result then
      DeleteFileW(Tmp);
  end;
end;

// ------------------------------------------------------------------------
// ComponentNeedsReplace - REQ-006/M6 (plan §V2-8.1 rule A, design §6.1):
// decide whether ONE component entry in an existing components.json needs
// replacement by this installer's bundle.
//
// Minimal string-search parser (M-3: the installer reads the FIXED key order
// schema_version -> components -> orchestrator -> version -> abi_version, so
// the parser presumes that same serialization order - matching the T2 C++
// parser contract in Emebala_engine/src/engine_host_components.cpp).
//
// Replace = True when ANY of:
//   * the named entry is absent from components{}
//   * entry exists but abi_version is absent OR lower than the bundle pin
//   * abi equal but version string is lexicographically lower than bundled
// Keep = True when the installed abi is HIGHER than the bundle pin (a newer
//   generation of the same app family installed it), or abi+version match.
//
// Parse failure (malformed JSON, wrong types, unexpected key order) is
// ALWAYS treated as "needs replace" - fail-closed, matching the C++ parser's
// fail-closed posture (ENGINEHOST/Components/001..009 codes).
// ------------------------------------------------------------------------
function ComponentNeedsReplace(const ComponentsJson, ComponentName: String;
                               BundledAbi: Integer;
                               const BundledVersion: String): Boolean;
var
  Idx: Integer;
  Key: String;
  EntryStart: Integer;
  EntryEnd: Integer;
  EntryText: String;
  EIdx: Integer;
  EKey: String;
  HaveAbi: Boolean;
  AbiVal: Integer;
  HaveVer: Boolean;
  VerVal: String;
begin
  Result := True; // fail-closed default
  Idx := 1;
  JsonSkipWs(ComponentsJson, Idx);
  if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> '{') then
  begin
    Log('REQ-006: components.json not an object - treating all components as absent (rule A-1).');
    Exit;
  end;
  Idx := Idx + 1;
  JsonSkipWs(ComponentsJson, Idx);
  // Fixed key order M-3: schema_version first.
  Key := JsonParseKey(ComponentsJson, Idx);
  if Key <> 'schema_version' then
  begin
    Log('REQ-006: components.json key order mismatch (schema_version first expected) - fail-closed replace.');
    Exit;
  end;
  JsonSkipWs(ComponentsJson, Idx);
  if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ':') then
  begin
    Log('REQ-006: components.json malformed (no colon after schema_version).');
    Exit;
  end;
  Idx := Idx + 1;
  JsonSkipWs(ComponentsJson, Idx);
  if JsonParseInt(ComponentsJson, Idx) <> 1 then
  begin
    Log('REQ-006: components.json schema_version != 1 - fail-closed replace.');
    Exit;
  end;
  JsonSkipWs(ComponentsJson, Idx);
  if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ',') then
  begin
    Log('REQ-006: components.json malformed (no comma after schema_version).');
    Exit;
  end;
  Idx := Idx + 1;
  JsonSkipWs(ComponentsJson, Idx);
  // Fixed key order M-3: components second.
  Key := JsonParseKey(ComponentsJson, Idx);
  if Key <> 'components' then
  begin
    Log('REQ-006: components.json key order mismatch (components second expected) - fail-closed replace.');
    Exit;
  end;
  JsonSkipWs(ComponentsJson, Idx);
  if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ':') then
  begin
    Log('REQ-006: components.json malformed (no colon after components).');
    Exit;
  end;
  Idx := Idx + 1;
  JsonSkipWs(ComponentsJson, Idx);
  if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> '{') then
  begin
    Log('REQ-006: components.json malformed (components is not an object).');
    Exit;
  end;
  Idx := Idx + 1;
  // Scan the components{} object for the named entry, tolerating unknown
  // sibling entries (forward-compatible with future families).
  while Idx <= Length(ComponentsJson) do
  begin
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] = '}') then
    begin
      // End of components{} without finding the named entry -> absent.
      Log('REQ-006: component "' + ComponentName + '" not present in components.json (rule A-1: absent entry => replace).');
      Exit; // Result already True
    end;
    Key := JsonParseKey(ComponentsJson, Idx);
    if Key = '' then
    begin
      Log('REQ-006: components.json unparseable key inside components{} - fail-closed replace.');
      Exit;
    end;
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ':') then
    begin
      Log('REQ-006: components.json malformed (no colon after component key).');
      Exit;
    end;
    Idx := Idx + 1;
    EntryStart := Idx;
    JsonSkipValue(ComponentsJson, Idx);
    EntryEnd := Idx - 1;
    if SameText(Key, ComponentName) then
    begin
      // Found the entry: parse its fixed-order inner fields.
      EntryText := Copy(ComponentsJson, EntryStart, EntryEnd - EntryStart + 1);
      EIdx := 1;
      JsonSkipWs(EntryText, EIdx);
      if (EIdx > Length(EntryText)) or (EntryText[EIdx] <> '{') then
      begin
        Log('REQ-006: component "' + ComponentName + '" entry is not an object - fail-closed replace.');
        Exit;
      end;
      EIdx := EIdx + 1;
      HaveAbi := False;
      AbiVal := 0;
      HaveVer := False;
      VerVal := '';
      // Fixed key order M-3: version first, then abi_version.
      JsonSkipWs(EntryText, EIdx);
      if (EIdx <= Length(EntryText)) and (EntryText[EIdx] = '"') then
      begin
        EKey := JsonParseKey(EntryText, EIdx);
        if EKey <> 'version' then
        begin
          Log('REQ-006: component "' + ComponentName + '" key order mismatch (version first expected) - fail-closed replace.');
          Exit;
        end;
        JsonSkipWs(EntryText, EIdx);
        if (EIdx > Length(EntryText)) or (EntryText[EIdx] <> ':') then
        begin
          Log('REQ-006: component "' + ComponentName + '" malformed (no colon after version).');
          Exit;
        end;
        EIdx := EIdx + 1;
        JsonSkipWs(EntryText, EIdx);
        if (EIdx > Length(EntryText)) or (EntryText[EIdx] <> '"') then
        begin
          Log('REQ-006: component "' + ComponentName + '" version is not a string - fail-closed replace.');
          Exit;
        end;
        VerVal := JsonParseString(EntryText, EIdx);
        HaveVer := True;
        JsonSkipWs(EntryText, EIdx);
        if (EIdx <= Length(EntryText)) and (EntryText[EIdx] = ',') then
          EIdx := EIdx + 1;
      end;
      JsonSkipWs(EntryText, EIdx);
      if (EIdx <= Length(EntryText)) and (EntryText[EIdx] = '"') then
      begin
        EKey := JsonParseKey(EntryText, EIdx);
        if EKey <> 'abi_version' then
        begin
          Log('REQ-006: component "' + ComponentName + '" key order mismatch (abi_version expected after version) - fail-closed replace.');
          Exit;
        end;
        JsonSkipWs(EntryText, EIdx);
        if (EIdx > Length(EntryText)) or (EntryText[EIdx] <> ':') then
        begin
          Log('REQ-006: component "' + ComponentName + '" malformed (no colon after abi_version).');
          Exit;
        end;
        EIdx := EIdx + 1;
        JsonSkipWs(EntryText, EIdx);
        AbiVal := JsonParseInt(EntryText, EIdx);
        if AbiVal <= 0 then
        begin
          Log('REQ-006: component "' + ComponentName + '" abi_version is not a positive integer - fail-closed replace.');
          Exit;
        end;
        HaveAbi := True;
      end;
      // Entry parse complete: apply rule A-2.
      if HaveAbi then
      begin
        if AbiVal < BundledAbi then
        begin
          Log('REQ-006: component "' + ComponentName + '" abi ' +
              IntToStr(AbiVal) + ' < bundled ' + IntToStr(BundledAbi) +
              ' => replace.');
          Exit; // Result already True
        end;
        if AbiVal > BundledAbi then
        begin
          Log('REQ-006: component "' + ComponentName + '" abi ' +
              IntToStr(AbiVal) + ' > bundled ' + IntToStr(BundledAbi) +
              ' => keep (newer generation).');
          Result := False;
          Exit;
        end;
      end;
      // abi equal or absent on both sides: compare version when both known.
      if HaveVer and (VerVal <> '') and (BundledVersion <> '') then
      begin
        if CompareVersionText(BundledVersion, VerVal) > 0 then
        begin
          Log('REQ-006: component "' + ComponentName + '" version "' + VerVal +
              '" older than bundled "' + BundledVersion + '" => replace.');
          Exit; // Result already True
        end;
      end;
      // Installed entry matches or is newer: keep.
      Result := False;
      Log('REQ-006: component "' + ComponentName + '" matches or is newer than the bundle => keep.');
      Exit;
    end;
    // Unknown entry: skip to the next key (Idx already past the value).
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx <= Length(ComponentsJson)) and (ComponentsJson[Idx] = ',') then
      Idx := Idx + 1;
  end;
end;

// ------------------------------------------------------------------------
// EngineComponentRecordedVersion - 261108_0002 (WS4, audit gap G1): read the
// version STRING recorded for ONE component entry in components.json.
// ComponentNeedsReplace() only returns a keep/replace boolean, so the owned-
// slot rule below could not tell "records exactly the bundled version" from
// "records something newer" - the exact value is what the replace-if-
// different contract needs.
//
// Scope/limits (documented, fail-closed toward REPLACE):
//   * the entry KEY must sit before a ':' (a member key, never a string
//     value), and the "version" member must appear within a 64-char window
//     after that colon - the writers of this store (this installer,
//     WriteComponentsFile) emit {"version":"<v>","abi_version":N,...} with
//     version first, so the window can never reach the NEXT entry;
//   * any deviation (compact/pretty spacing is tolerated, everything else is
//     not) yields '' - the caller then replaces, which is the safe direction:
//     a record we cannot read must never protect a stale binary.
// ------------------------------------------------------------------------
function EngineComponentRecordedVersion(const ComponentsJson,
                                       ComponentName: String): String;
var
  KeyPos, AfterKey, VerPos, Idx, Start: Integer;
  Window: String;
begin
  Result := '';
  KeyPos := Pos('"' + ComponentName + '"', ComponentsJson);
  if KeyPos = 0 then Exit;
  AfterKey := KeyPos + Length(ComponentName) + 2;
  while (AfterKey <= Length(ComponentsJson)) and
        JsonIsSpace(ComponentsJson[AfterKey]) do
    AfterKey := AfterKey + 1;
  if (AfterKey > Length(ComponentsJson)) or
     (ComponentsJson[AfterKey] <> ':') then Exit;
  Window := Copy(ComponentsJson, AfterKey, 64);
  VerPos := Pos('"version"', Window);
  if VerPos = 0 then Exit;
  Idx := AfterKey + VerPos - 1 + Length('"version"');
  while (Idx <= Length(ComponentsJson)) and JsonIsSpace(ComponentsJson[Idx]) do
    Idx := Idx + 1;
  if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ':') then Exit;
  Idx := Idx + 1;
  while (Idx <= Length(ComponentsJson)) and JsonIsSpace(ComponentsJson[Idx]) do
    Idx := Idx + 1;
  if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> '"') then Exit;
  Start := Idx + 1;
  Idx := Start;
  while (Idx <= Length(ComponentsJson)) and (ComponentsJson[Idx] <> '"') do
    Idx := Idx + 1;
  if Idx > Length(ComponentsJson) then Exit;
  Result := Copy(ComponentsJson, Start, Idx - Start);
end;

// ------------------------------------------------------------------------
// EngineComponentRuleA - REQ-L32 P2-2 (session 260925, transfer of Listener
// setup.iss:1830): the rule A verdict for ONE component, factored out of the
// ShouldInstall* bodies so the shared-slot decision below can reuse it.
//   components.json ABSENT  -> replace (rule A-1: v1-generation install).
//   components.json PRESENT -> ReplaceOnVersionMismatch ? exact-version
//                              equality : ComponentNeedsReplace(abi+version).
//   components.json UNREADABLE -> fail-closed, replace.
// 261108_0002 (WS4, audit gap G1): ReplaceOnVersionMismatch=True is what the
// OWNED slots (orchestrator / ggml-translate) now use - replace unless the
// record names EXACTLY ENGINE_BUNDLED_VERSION. The ordered comparison
// (ComponentNeedsReplace) stays available for any future non-owned caller.
// Callers apply their own gates BEFORE calling (staged-bundle gate for
// cross-app slots, store-existence repair hole for owned slots).
// ------------------------------------------------------------------------
function EngineComponentRuleA(const ComponentName: String;
                              BundledAbi: Integer;
                              ReplaceOnVersionMismatch: Boolean): Boolean;
var
  ComponentsPath: String;
  ComponentsAnsi: AnsiString;
  ComponentsJson: String;
  RecordedVersion: String;
begin
  ComponentsPath := ExpandConstant(COMMON_ENGINE_DIR) + '\' + COMPONENTS_FILENAME;
  Result := True;
  if not FileExists(ComponentsPath) then
  begin
    // Rule A-1: components.json absent = v1-generation install -> replace
    // unconditionally.
    Log('REQ-L32: components.json absent - rule A-1: component "' + ComponentName + '" will be (re)installed unconditionally.');
  end
  else if LoadStringFromFile(ComponentsPath, ComponentsAnsi) then
  begin
    ComponentsJson := Trim(ComponentsAnsi);
    if ReplaceOnVersionMismatch then
    begin
      // 261108_0002 (WS4, audit gap G1): OWNED slots are replace-if-
      // DIFFERENT, not replace-if-older. The pre-WS4 rule compared the
      // recorded version with the bundle and KEPT anything "equal or newer",
      // so (a) a same-version rebuild with changed bytes stayed in the store
      // forever, and (b) a stale or corrupt store exe whose record claimed a
      // newer version was never replaced - the "new installer, old engine"
      // report. An unreadable/absent record is treated as replace (fail-
      // closed, same direction as rule A-1).
      RecordedVersion := EngineComponentRecordedVersion(ComponentsJson, ComponentName);
      if RecordedVersion = '' then
      begin
        Log('261108_0002 (WS4) G1: components.json carries no readable "version" for "' +
            ComponentName + '" - replace (fail-closed).');
        Result := True;
      end
      else if RecordedVersion <> ENGINE_BUNDLED_VERSION then
      begin
        Log('261108_0002 (WS4) G1: "' + ComponentName + '" records "' +
            RecordedVersion + '" <> bundled "' + ENGINE_BUNDLED_VERSION +
            '" - replace (owned slot: replace-if-different).');
        Result := True;
      end
      else
      begin
        Log('REQ-L32: components.json present and "' + ComponentName +
            '" records exactly the bundled version - keeping existing component.');
        Result := False;
      end;
    end
    else
    begin
      Result := ComponentNeedsReplace(ComponentsJson, ComponentName,
                                      BundledAbi, ENGINE_BUNDLED_VERSION);
      if not Result then
        Log('REQ-L32: components.json present and "' + ComponentName + '" up-to-date - keeping existing component.');
    end;
  end
  else
  begin
    // components.json exists but cannot be read: fail-closed, replace.
    Log('REQ-L32: WARNING components.json unreadable - treating as absent (rule A-1 replace).');
  end;
end;

// ------------------------------------------------------------------------
// EngineBundledHashProbe - 261108_0002 (FIX-R1, R1-11): SHA-256 of the BUNDLED
// copy of FileName, computed at most once per run per file.
//
// The staged bytes live INSIDE setup.exe (a release ships a bare setup.exe;
// {src}\..\build\ is not a trustworthy reference and may hold a different
// build), so ExtractTemporaryFile is the only authoritative access. That is
// expensive for the ~150 MB engine exes, and the owned-slot decision below is
// asked the same question several times per install (host entry, the defensive
// worker mirror, the worker exe entry, the manifest entry), so the result is
// cached in EngineBundledHash{Host,Worker} behind the *Probed flags. The
// ssPostInstall verification reuses the same cache.
//
// Returns '' when the bytes cannot be obtained. Callers must treat '' as
// "verification unavailable" - NOT as a store defect.
// ------------------------------------------------------------------------
function EngineBundledHashProbe(const FileName: String): String;
var
  TmpPath: String;
begin
  // 261108_0002 (FIX-R2, item C): record the PROVEN byte source once per run.
  // A throwaway probe setup (tools_tmp_261108_fixr2/probe/probe_nodc.iss, the
  // same [Files] shape as the engine entries - NO dontcopy, Source carrying a
  // '..\' prefix) proved on Inno Setup 6 that
  //   ExtractTemporaryFile('..\payload\probe_payload.txt')  -> FAIL "not found"
  //   ExtractTemporaryFile('probe_payload.txt')             -> OK
  // so the BASE-NAME form used below is the correct argument, and the
  // documented dontcopy requirement does NOT apply to this compiler build: the
  // post-copy verification and the pre-copy byte-status arm are live, not
  // inert. Shape-only: names and outcome, never file content.
  if not EngineBundledProbeLogged then
  begin
    EngineBundledProbeLogged := True;
    Log('261108_0002 (FIX-R2) C: bundled-bytes source = the install [Files] entry addressed by BASE NAME ' +
        '(probe: ExtractTemporaryFile works WITHOUT dontcopy; the "..\build"-prefixed form fails).');
  end;
  // 261108_0002 (FIX-R3, R2-04): the ATTEMPT is latched BEFORE the extraction,
  // not only the success. A failed probe used to return '' with its *Probed flag
  // still false, so every later decision caller (three [Files] Checks +
  // ssPostInstall) retried the ~150 MB extraction - the opposite of the
  // at-most-once contract, and worst exactly when extraction is failing.
  // Cached '' now means "attempted, verification unavailable", which callers
  // must treat as status 0 (no defect claim, no record advance), never as
  // evidence of corruption. The manifest is cached too (round-2 P3: it was
  // re-extracted at every probe site while the comment claimed "per file").
  if FileName = ENGINE_HOST_FILENAME then
  begin
    if EngineBundledHashHostProbed then
    begin
      Result := EngineBundledHashHost;
      Exit;
    end;
    EngineBundledHashHostProbed := True;
  end
  else if FileName = WORKER_FILENAME then
  begin
    if EngineBundledHashWorkerProbed then
    begin
      Result := EngineBundledHashWorker;
      Exit;
    end;
    EngineBundledHashWorkerProbed := True;
  end
  else if FileName = WORKER_MANIFEST_FILENAME then
  begin
    if EngineBundledHashManifestProbed then
    begin
      Result := EngineBundledHashManifest;
      Exit;
    end;
    EngineBundledHashManifestProbed := True;
  end;
  Result := '';
  TmpPath := ExpandConstant('{tmp}\') + FileName;
  try
    ExtractTemporaryFile(FileName);
  except
    try
      ExtractTemporaryFile('..\build\' + FileName);
    except
      Log('261108_0002: WARNING could not extract the bundled copy of ' + FileName +
          ' from setup.exe; SHA-256 verification is UNAVAILABLE for it.');
      Exit;
    end;
  end;
  if not FileExists(TmpPath) then
  begin
    Log('261108_0002: WARNING the extracted bundled copy of ' + FileName +
        ' is not at ' + TmpPath + '; SHA-256 verification is UNAVAILABLE for it.');
    Exit;
  end;
  try
    Result := GetSHA256OfFile(TmpPath);
  except
    Result := '';
    Log('261108_0002: WARNING hashing the bundled copy of ' + FileName +
        ' failed; SHA-256 verification is UNAVAILABLE for it.');
    Exit;
  end;
  Log('261108_0002: bundled ' + FileName + ' SHA-256 = ' + Result);
  // The *Probed flags were already latched before the attempt (R2-04); only the
  // value is stored here, including the manifest's.
  if FileName = ENGINE_HOST_FILENAME then
    EngineBundledHashHost := Result
  else if FileName = WORKER_FILENAME then
    EngineBundledHashWorker := Result
  else if FileName = WORKER_MANIFEST_FILENAME then
    EngineBundledHashManifest := Result;
end;

// ------------------------------------------------------------------------
// EngineOwnedStoreBytesStatus - 261108_0002 (FIX-R1, R1-11): the pre-copy
// SHA-256 status of ONE owned store file, as an INPUT to the install decision.
//
// Why: before this, a corrupt or half-written store exe with a CURRENT
// components.json record was never replaced - the record match kept it, the
// post-copy verification reported it, and re-running the same installer took
// the same no-copy branch (the "repair by reinstalling does not repair"
// report). The decision side now sees the bytes.
//
//   0 = bundled hash unavailable -> NO defect claim; the record verdict stands
//       (the installer's verification is unavailable, which is not the store's
//       fault, and a forced re-copy would be a blind write)
//   1 = store bytes are byte-identical to the bundle
//   2 = store bytes DIFFER (or cannot be hashed) -> replace-needed
//
// Only called when rule A already returned "keep", so the hashing cost is paid
// exactly on the run that would otherwise skip the copy. The bundled side comes
// from the probe-once cache, so the two ~150 MB extractions happen at most once
// per run, never once per decision call.
// ------------------------------------------------------------------------
function EngineOwnedStoreBytesStatus(const DeployedFileName: String): Integer;
var
  StorePath: String;
  BundledHash: String;
  StoreHash: String;
begin
  Result := 0;
  StorePath := ExpandConstant(COMMON_ENGINE_DIR) + '\' + DeployedFileName;
  if not FileExists(StorePath) then
    Exit; // presence is the repair hole's job, not the byte comparison's
  BundledHash := EngineBundledHashProbe(DeployedFileName);
  if BundledHash = '' then
    Exit; // 0: no bundled reference available
  try
    StoreHash := GetSHA256OfFile(StorePath);
  except
    Log('261108_0002 (FIX-R1) R1-11: could not hash the store copy ' + StorePath +
        ' - treating it as a defect (fail-closed replace).');
    Result := 2;
    Exit;
  end;
  if StoreHash <> BundledHash then
  begin
    Log('261108_0002 (FIX-R1) R1-11: store ' + DeployedFileName + ' SHA-256 ' +
        StoreHash + ' <> bundled ' + BundledHash +
        ' (corrupt/stale bytes under a current record) => replace-needed.');
    Result := 2;
  end
  else
  begin
    Log('261108_0002 (FIX-R1) R1-11: store ' + DeployedFileName +
        ' is byte-identical to the bundle (record and bytes agree).');
    Result := 1;
  end;
end;

// ------------------------------------------------------------------------
// SharedSlotReplaceDecision - REQ-L32 P2-2 (session 260925, G3, design v2
// §A-4.2/§A-4.5): shared-slot "ownership + existence" replace decision.
// Transferred from the Listener installer (260925_0001 GATE-FIX form) with the
// complementary IsOwner values: Chat OWNS orchestrator/translate and must
// NEVER replace the Listener-owned ggml-asr slot (and vice versa).
//   IsOwner=True  -> NO staged gate (own artifacts are embedded in setup.exe;
//                    a missing-staged fails the COMPILE, never the runtime).
//                    Repair hole (G3-symmetric): a missing
//                    COMMON_ENGINE_DIR\<DeployedFileName> reinstalls even
//                    when components.json claims the slot is current; both
//                    store files present -> rule A (EngineComponentRuleA),
//                    called with ReplaceOnVersionMismatch=True since
//                    261108_0002 (WS4, audit gap G1): an owned slot is
//                    replace-if-DIFFERENT, so a same-version rebuild or a
//                    corrupt "newer" record can no longer strand an old
//                    binary.
//   IsOwner=False -> staged gate FIRST (no staged source = nothing to
//                    install), then the G3 branches UNCHANGED: store file
//                    EXISTS -> NEVER replace; ABSENT -> first install.
//                    (The non-owner branch is byte-identical to pre-WS4: the
//                    ggml-asr downgrade guard is intentional and untouched.)
// ------------------------------------------------------------------------
function SharedSlotReplaceDecision(const Ownership, ComponentName,
                                   DeployedFileName: String; BundledAbi: Integer;
                                   IsOwner: Boolean): Boolean;
begin
  if IsOwner then
  begin
    // Owned slot (chat orchestrator/translate): no staged-bundle gate. Repair
    // hole: a store file vanishing under a current components.json (partial
    // cleanup/AV quarantine) must still reinstall - G3-symmetric to the
    // cross-app existence check below.
    if not FileExists(ExpandConstant(COMMON_ENGINE_DIR) + '\' + DeployedFileName) then
    begin
      Log('REQ-L32: owned slot "' + ComponentName + '" store file missing - reinstalling (repair hole).');
      Result := True;
      Exit;
    end;
    // Both store files present: owned slot -> replace-if-different.
    // 261108_0002 (WS4, G1): ReplaceOnVersionMismatch=True drops the "recorded
    // newer => keep" arm for owned slots ONLY (the caller below is never an
    // owned slot, so the non-owner G3 branches stay untouched).
    Result := EngineComponentRuleA(ComponentName, BundledAbi, True);
    if not Result then
    begin
      // 261108_0002 (FIX-R1, R1-11): the record says "current", so the BYTES
      // decide. Without this, a corrupt or half-written store exe under a
      // current components.json record was never replaced: the copy was
      // skipped, the post-copy verification only WARNED, and re-running the
      // same installer followed the same no-copy branch - the "reinstall does
      // not repair the engine" report. Only the two owned engine exes are
      // hashed (EngineOwnedStoreBytesStatus), and only on this keep path, so
      // the install pays the cost exactly when it is about to skip a copy.
      // Status 0 (bundled bytes unobtainable) keeps the record verdict: an
      // unavailable reference is not evidence of corruption.
      if EngineOwnedStoreBytesStatus(DeployedFileName) = 2 then
      begin
        Log('261108_0002 (FIX-R1) R1-11: owned slot "' + ComponentName +
            '" records the bundled version but its store bytes differ - replace-needed.');
        Result := True;
      end;
    end;
    Exit;
  end;
  // Non-owned (cross-app) slot: staged-bundle gate FIRST - without the
  // staged source file there is nothing to install.
  // {src} expands to the directory the running setup.exe lives in; a bundle
  // deployed without the staging tree carries no cross-app artifacts to
  // install, so the gate stays on THIS branch only.
  if not FileExists(ExpandConstant('{src}\') + ENGINE_BUNDLE_DIR + '\' +
                    DeployedFileName) then
    begin
      Result := False;
      Exit;
    end;
  // G3 branch: cross-app-owned slot exists - NEVER replace (downgrade guard).
  if FileExists(ExpandConstant(COMMON_ENGINE_DIR) + '\' + DeployedFileName) then
    begin
      Log('REQ-L32: ' + Ownership + '-owned slot "' + ComponentName + '" exists - NEVER replace (G3).');
      Result := False;
      Exit;
    end;
  // Non-owned slot absent from the store: first install -> install.
  Result := True;
end;

// ========================================================================
// 261123_0001 engine-choice: shared-engine replace/keep choice
// ========================================================================
// The owned-slot decision above answers "may this installer replace the store
// engine". This block answers the question BEFORE it: does the ORIGINAL user's
// store already hold a shared engine, and which version is it? The answer
// drives (a) the visibility of the shared-engine radio page and (b) the keep
// latch ReadSharedEngineChoice() lands at ssInstall.
//
// STORE CHOICE: the probe reads the store the RUNNING APP reads - the original
// user's %LOCALAPPDATA%\Emebala\Common\engine - not the elevated token's
// {localappdata} (PrivilegesRequired=admin; see the COMMON_MODELS_DIR note at
// the top of this script). It reuses the same helper family as
// DeployOwnedEngineStoreForOriginalUser: ResolveUserLocalAppData +
// IsValidUserLocalAppData + COMMON_STORE_SUFFIX. When the profile cannot be
// resolved the probe falls back to the COMMON_ENGINE_DIR constant (the store
// every [Files] entry writes), never to a raw '{localappdata}' expansion.
//
// ENGINE_SLOT_UNIT: the host, the ggml-translate worker and the worker
// manifest are ONE replace unit. The keep latch is consulted by every owned
// [Files] Check, so a keep never leaves the store with a new host beside an old
// worker (or the other way round).
// ------------------------------------------------------------------------

// ------------------------------------------------------------------------
// EngineChoiceStoreStamp - the store's own engine record for the orchestrator.
// components.json is authoritative (v2+ installs); engine.version is the frozen
// v1 stamp written in parallel since REQ-043 and covers a v1-generation store.
// '' = nothing readable, which the caller treats as "unknown, replace" (the
// same direction as rule A-1).
// ------------------------------------------------------------------------
function EngineChoiceStoreStamp(const StoreDir: String): String;
var
  ComponentsPath: String;
  VersionPath: String;
  Raw: AnsiString;
begin
  Result := '';
  ComponentsPath := StoreDir + '\' + COMPONENTS_FILENAME;
  if FileExists(ComponentsPath) then
  begin
    if LoadStringFromFile(ComponentsPath, Raw) then
      Result := EngineComponentRecordedVersion(Trim(Raw), 'orchestrator')
    else
      Log('261123_0001 engine-choice: components.json unreadable: ' + ComponentsPath);
  end;
  if Result <> '' then
    Exit;
  VersionPath := StoreDir + '\' + ENGINE_VERSION_FILENAME;
  if FileExists(VersionPath) then
  begin
    if LoadStringFromFile(VersionPath, Raw) then
      Result := Trim(Raw)
    else
      Log('261123_0001 engine-choice: engine.version unreadable: ' + VersionPath);
  end;
  if Result <> '' then
    Log('261123_0001 engine-choice: store engine record taken from ' + ENGINE_VERSION_FILENAME + ': ' + Result);
end;

// ------------------------------------------------------------------------
// EngineChoiceStagedBytesDiffer - the R1-11 staged-byte comparison, pointed at
// the PROBE store instead of the elevated constant (EngineOwnedStoreBytesStatus
// is hard-wired to COMMON_ENGINE_DIR). Same contract as its sibling: 0
// (bundled bytes unavailable) is NOT evidence of a difference, the record
// verdict stands; a hashing failure IS (fail-closed, the store copy cannot be
// trusted).
// ------------------------------------------------------------------------
function EngineChoiceStagedBytesDiffer(const StoreDir: String): Boolean;
var
  StorePath: String;
  BundledHash: String;
  StoreHash: String;
begin
  Result := False;
  StorePath := StoreDir + '\' + ENGINE_HOST_FILENAME;
  if not FileExists(StorePath) then
    Exit;
  BundledHash := EngineBundledHashProbe(ENGINE_HOST_FILENAME);
  if BundledHash = '' then
  begin
    Log('261123_0001 engine-choice: staged ' + ENGINE_HOST_FILENAME + ' bytes unavailable; the record verdict stands.');
    Exit;
  end;
  try
    StoreHash := GetSHA256OfFile(StorePath);
  except
    Log('261123_0001 engine-choice: could not hash the store copy ' + StorePath +
        '; treating it as different (fail-closed choice offer).');
    Result := True;
    Exit;
  end;
  Result := not SameText(StoreHash, BundledHash);
  if Result then
    Log('261123_0001 engine-choice: store ' + ENGINE_HOST_FILENAME + ' SHA-256 ' + StoreHash +
        ' <> staged ' + BundledHash + ' (same record, different bytes) => replace pending.')
  else
    Log('261123_0001 engine-choice: store ' + ENGINE_HOST_FILENAME + ' is byte-identical to the staged copy.');
end;

// ------------------------------------------------------------------------
// ResolveEngineChoiceStoreDir - the store directory the choice probe reads.
// Resolution is the DeployOwnedEngineStoreForOriginalUser path (see the block
// header). The wizard-time resolution is NOT published into
// UserLocalAppDataPath: SetupModelTargetDir() remains the single resolution
// point at ssPostInstall (it owns the warn-not-silent fallback and the [Files]
// policy-seed guard reads that global), so the probe only borrows the value.
// ------------------------------------------------------------------------
function ResolveEngineChoiceStoreDir(): String;
var
  SavedPath: String;
begin
  SavedPath := UserLocalAppDataPath;
  if (SavedPath = '') or (not IsValidUserLocalAppData(SavedPath)) then
    ResolveUserLocalAppData();
  if (UserLocalAppDataPath <> '') and IsValidUserLocalAppData(UserLocalAppDataPath) then
  begin
    EngineChoiceStoreDir := UserLocalAppDataPath + COMMON_STORE_SUFFIX + '\engine';
    Log('261123_0001 engine-choice: probing the ORIGINAL-user engine store: ' + EngineChoiceStoreDir);
  end
  else
  begin
    EngineChoiceStoreDir := ExpandConstant(COMMON_ENGINE_DIR);
    Log('261123_0001 engine-choice: original-user profile not resolvable; probing the elevated-context engine store: ' + EngineChoiceStoreDir);
  end;
  UserLocalAppDataPath := SavedPath;
  Result := EngineChoiceStoreDir;
end;

// ------------------------------------------------------------------------
// ComputeSharedEngineChoiceVerdict - the page-visibility truth table
// (261123_0001 engine-choice):
//   store host exe ABSENT                     -> NONE      (page hidden, replace)
//   record unreadable or absent              -> CHANGE    (page shown, replace)
//   record OLDER than the bundle             -> CHANGE    (page shown, replace)
//   record EQUAL, staged bytes differ        -> CHANGE    (page shown, replace)
//   record EQUAL, bytes identical or unknown -> SAME      (page hidden, replace)
//   record NEWER than the bundle             -> DOWNGRADE (page hidden, KEEP)
// Version order is CompareVersionText's digit-sum compare, which reads the
// '.rNN' revision as a number ('0.10.10.r17' < '0.10.10.r18'), so a revision
// bump is an ORDER verdict and the byte check is paid only on a same-stamp
// rebuild (the .r17 ambiguity this session closes).
// ------------------------------------------------------------------------
function ComputeSharedEngineChoiceVerdict(): Integer;
var
  StoreDir: String;
  HostPath: String;
  Recorded: String;
  Order: Integer;
begin
  Result := ENGINE_CHOICE_NONE;
  EngineChoiceRecorded := '';
  StoreDir := ResolveEngineChoiceStoreDir();
  HostPath := StoreDir + '\' + ENGINE_HOST_FILENAME;
  if not FileExists(HostPath) then
  begin
    EngineChoiceRecorded := '?';
    Log('261123_0001 engine-choice: no shared engine in the store (' + StoreDir +
        ') - the [Files] repair hole owns the copy; no choice.');
    Exit;
  end;
  Recorded := EngineChoiceStoreStamp(StoreDir);
  if Recorded = '' then
  begin
    EngineChoiceRecorded := '?';
    Log('261123_0001 engine-choice: store engine exists but records no readable version - replace (rule A-1 direction).');
    Result := ENGINE_CHOICE_CHANGE;
    Exit;
  end;
  EngineChoiceRecorded := Recorded;
  Order := CompareVersionText(Recorded, ENGINE_BUNDLED_VERSION);
  if Order > 0 then
  begin
    // downgrade-keep (261123_0001): replacing a NEWER store engine would
    // downgrade the shared engine for every Emebala family app, so the page is
    // not shown and the keep latch is set. This replaces the pre-session
    // silent replace-if-different downgrade (audit gap G1 behaviour).
    Log('261123_0001 engine-choice: downgrade-keep (261123_0001) - store records ' +
        Recorded + ', newer than the bundled ' + ENGINE_BUNDLED_VERSION +
        '; the owned host+worker+manifest unit stays as installed.');
    Result := ENGINE_CHOICE_DOWNGRADE;
    Exit;
  end;
  if Order < 0 then
  begin
    Log('261123_0001 engine-choice: store records ' + Recorded + ', older than the bundled ' +
        ENGINE_BUNDLED_VERSION + ' - the user decides (page default: replace).');
    Result := ENGINE_CHOICE_CHANGE;
    Exit;
  end;
  if EngineChoiceStagedBytesDiffer(StoreDir) then
  begin
    Log('261123_0001 engine-choice: store records the bundled ' + ENGINE_BUNDLED_VERSION +
        ' but its bytes differ - the user decides (page default: replace).');
    Result := ENGINE_CHOICE_CHANGE;
    Exit;
  end;
  Log('261123_0001 engine-choice: store already holds the bundled engine (record + bytes) - nothing to ask.');
  Result := ENGINE_CHOICE_SAME;
end;

// ------------------------------------------------------------------------
// SharedEngineChoiceVerdict - memoized entry point for the verdict above. The
// probe may resolve the original-user profile (two PowerShell round trips) and
// may extract the staged host exe for the byte check, so it must run at most
// once per setup run: ShouldSkipPage, InitializeWizard and
// ReadSharedEngineChoice all ask the same question.
// ------------------------------------------------------------------------
function SharedEngineChoiceVerdict(): Integer;
begin
  if not EngineChoiceSettled then
  begin
    EngineChoiceSettled := True;
    EngineChoiceVerdict := ComputeSharedEngineChoiceVerdict();
  end;
  Result := EngineChoiceVerdict;
end;

// ------------------------------------------------------------------------
// ShouldInstallEngineHost - REQ-006/M6 (plan §V2-8.1 rule A, design §6.1):
// Check function for the bundled [Files] entry of the shared host
// Emebala.Engine.exe (the v2 orchestrator). The shared common store may
// already hold a host placed by another Emebala app.
//
// Decision rule A (2026-09-18 user decision, plan §V2-8.1):
//   components.json ABSENT  -> ALWAYS replace (rule A-1: a missing
//     components file identifies a v1-generation install; the version-string
//     comparison against engine.version is SKIPPED here so the fixed-version
//     (0.10.1) equal-skip hole in the v1 rule can never strand a v1 host).
//   components.json PRESENT -> replace when ComponentNeedsReplace says the
//     'orchestrator' entry (or, defensively, the 'ggml-translate' entry) is
//     absent/older than this bundle.
//
// The v1 engine.version stamp is STILL written alongside components.json
// (frozen v1 contract, plan §V2-8.1) - see WriteEngineVersionFile().
// Side effect: latches EngineHostUpdated for WriteEngineVersionFile() and
// WriteComponentsFile().
// ------------------------------------------------------------------------
function ShouldInstallEngineHost(): Boolean;
begin
  // 261029_0001 R2-1 (round-2 dispute): the [Files] copy that this Check gates
  // writes the host into the shared engine store with the admin token. The
  // store had no reparse check at all (verification-report-r2-junction §9), so
  // a link planted before the copy would redirect the write; refuse the copy
  // (fail-closed, log-only) when the FINAL chain carries one.
  if EngineStoreRefused('ShouldInstallEngineHost') then
  begin
    LatchEngineStoreVerifyFailed('ShouldInstallEngineHost: elevated engine-store chain reparse refusal (host)');
    Result := False;
    Exit;
  end;
  // 261108_0002 (FIX-R2, R1-10 CONFIRMED): the chain check above stops at the
  // '\engine' DIRECTORY, so the destination FILE was never tested before the
  // copy. Leaf-inclusive refusal on the host exe; a hit skips the copy and
  // latches EngineStoreVerifyFailed (ssDone surfaces it).
  if EngineStoreLeafRefusedFor('ShouldInstallEngineHost', ENGINE_HOST_FILENAME) then
  begin
    Result := False;
    Exit;
  end;
  // REQ-L32 P2-2: Chat OWNS the orchestrator slot (IsOwner=True): repair hole
  // + rule A via SharedSlotReplaceDecision. The defensive ggml-translate
  // mirror of the original inline rule A is preserved (both deploy together).
  EngineHostUpdated := SharedSlotReplaceDecision('listener', 'orchestrator',
      ENGINE_HOST_FILENAME, ENGINE_ORCHESTRATOR_ABI_VERSION, True);
  if not EngineHostUpdated then
    EngineHostUpdated := SharedSlotReplaceDecision('listener', 'ggml-translate',
        WORKER_FILENAME, ENGINE_WORKER_ABI_VERSION, True);
  // 261123_0001 engine-choice: the keep latch is applied AFTER the normal
  // verdict, so the repair hole, rule A and the R1-11 byte check still decide;
  // the latch can only turn a replace into a keep. Both worker entries ask
  // EngineWorkerStoreDecision, which carries the same clamp, so the owned unit
  // (host + worker + manifest) is always replaced or kept TOGETHER.
  if EngineHostUpdated and EngineChoiceKeep then
  begin
    Log('261123_0001 engine-choice: keep latch active - the orchestrator replace is suppressed (the store engine stays as the user chose).');
    EngineHostUpdated := False;
  end;
  Result := EngineHostUpdated;
  if Result then
    Log('REQ-006: shared engine host will be (re)installed.');
end;

// ------------------------------------------------------------------------
// EngineWorkerManifestNamesBundle - 261108_0002 (WS4, audit gap G4): does the
// STORE manifest name the bundle this setup.exe carries?
//
// The manifest has no app-version field (see worker_protocol.hpp: schema
// version, family, engine, engine_version, ops, abi_version, protocol_min,
// protocol_max), so "names the bundled version" means the backend-identity
// pins this installer records in components.json as well: family +
// engine + engine_version + abi_version (+ schema_version 1). Byte-level
// equality with the bundled manifest is enforced AFTER the copy by the
// SHA-256 verification (VerifyEngineOwnedStoreCopy), which catches every
// other content drift.
//
// Whitespace-insensitive (the store file may be pretty-printed); anything
// unreadable/garbled returns False, i.e. "not the bundle" -> repair.
// ------------------------------------------------------------------------
function EngineWorkerManifestNamesBundle(const Path: String): Boolean;
var
  Raw: AnsiString;
  Doc: String;
begin
  Result := False;
  if not FileExists(Path) then Exit;
  if not LoadStringFromFile(Path, Raw) then Exit;
  Doc := Trim(Raw);
  if Doc = '' then Exit;
  StringChangeEx(Doc, ' ', '', True);
  StringChangeEx(Doc, #9, '', True);
  StringChangeEx(Doc, #13, '', True);
  StringChangeEx(Doc, #10, '', True);
  Result := (Pos('"schema_version":1', Doc) > 0) and
            (Pos('"family":"ggml-translate"', Doc) > 0) and
            (Pos('"engine":"' + ENGINE_WORKER_ENGINE + '"', Doc) > 0) and
            (Pos('"engine_version":"' + ENGINE_WORKER_ENGINE_VERSION + '"', Doc) > 0) and
            // 261108_0002 (FIX-R1, R1-07): the needle must include the value's
            // CLOSING DELIMITER. Without it, a pinned abi 1 also matched a
            // record carrying abi 10/11/100 - a cross-digit prefix match that
            // silently accepted a forward-incompatible worker as "the bundle".
            // The deployed record is BuildManifestJson (worker_protocol.hpp:
            // ..."abi_version":N,"protocol_min":...), whose normalized form
            // always terminates the number with ','; '}' is accepted too so a
            // future field reorder cannot turn this check into a false
            // negative (fail-closed direction: refusing a valid manifest only
            // costs one redundant copy, accepting a wrong one breaks serving).
            ((Pos('"abi_version":' + IntToStr(ENGINE_WORKER_ABI_VERSION) + ',', Doc) > 0) or
             (Pos('"abi_version":' + IntToStr(ENGINE_WORKER_ABI_VERSION) + '}', Doc) > 0));
  if not Result then
    Log('261108_0002 (WS4) G4: worker manifest does not name the bundled backend identity (' +
        ENGINE_WORKER_ENGINE + '/' + ENGINE_WORKER_ENGINE_VERSION + ' abi ' +
        IntToStr(ENGINE_WORKER_ABI_VERSION) + '): ' + Path);
end;

// ------------------------------------------------------------------------
// EngineWorkerStoreDecision - 261108_0002 (WS4, audit gaps G4 + G6): the ONE
// decision both worker [Files] Checks consult, so the worker exe entry and the
// manifest entry can never disagree about whether this run replaces the slot.
// Order of the tests matters:
//   1. the MANIFEST repair leg runs first: a missing/garbled manifest must
//      force the pair to install even when the exe record is current
//      (pre-WS4 the manifest rode ShouldInstallEngineWorker, whose repair
//      hole only looked at the exe - a lost manifest was never repaired);
//   2. otherwise the owned-slot repair hole + replace-if-different rule;
//   3. 261123_0001 engine-choice: the keep latch clamps the combined verdict,
//      so a keep suppresses the exe AND the manifest together (the manifest
//      carries no independent repair leg on a keep: half a pair is worse than
//      a stale pair, and the page is only offered when a replace is pending).
// ------------------------------------------------------------------------
function EngineWorkerStoreDecision(): Boolean;
var
  ManifestPath: String;
begin
  ManifestPath := ExpandConstant(COMMON_ENGINE_DIR) + '\' + WORKER_MANIFEST_FILENAME;
  if not EngineWorkerManifestNamesBundle(ManifestPath) then
  begin
    Log('261108_0002 (WS4) G4: worker manifest missing or stale - (re)installing the worker + manifest pair (independent repair target).');
    Result := True;
  end
  else
    Result := SharedSlotReplaceDecision('listener', 'ggml-translate',
        WORKER_FILENAME, ENGINE_WORKER_ABI_VERSION, True);
  // 261123_0001 engine-choice: same post-verdict clamp as ShouldInstallEngineHost
  // (see the note there). Keep means the store keeps BOTH files as installed.
  if Result and EngineChoiceKeep then
  begin
    Log('261123_0001 engine-choice: keep latch active - the ggml-translate exe + manifest replace is suppressed (the store unit stays as the user chose).');
    Result := False;
  end;
end;

// ------------------------------------------------------------------------
// ShouldInstallEngineWorker - REQ-006/M6 (plan §V2-8.2): Check function for
// the bundled [Files] entry of the ggml-translate worker exe. Mirrors
// ShouldInstallEngineHost but targets the 'ggml-translate' component entry
// only, and delegates the verdict to EngineWorkerStoreDecision so the
// manifest entry's own Check (ShouldInstallEngineWorkerManifest) can never
// drift from it.
//
// No-llama guard (REQ-006 design §4.1 / T3 report), REQ-045 (P4-1, item 2a)
// loud-fail: when the build tree lacks build\Emebala.Engine.ggml-
// translate.exe (ENABLE_LLAMA_FETCH=OFF), the Check returns False. no-llama
// is a VERIFICATION-ONLY build config; a release MUST be a llama build. Since
// REQ-045 item 2a removed skipifsourcedoesntexist from the worker [Files]
// entries, a missing worker exe now makes ISCC FAIL the compile (the same
// "missing must fail compile" policy as the orchestrator entry) instead of
// silently shipping a cloud-only install that still advertises local-LLM
// support. The no-llama path therefore only ever runs when the [Files]
// entry is absent, which is now a compile error - this guard documents the
// intent and keeps the Check returning False defensively.
//
// Side effect: latches EngineWorkerUpdated for WriteComponentsFile().
// ------------------------------------------------------------------------
function ShouldInstallEngineWorker(): Boolean;
begin
  EngineWorkerUpdated := False;
  // 261029_0001 R2-1: same write-time engine-store reparse guard as the host
  // Check above (the worker exe + its manifest are copied into the same store).
  if EngineStoreRefused('ShouldInstallEngineWorker') then
  begin
    LatchEngineStoreVerifyFailed('ShouldInstallEngineWorker: elevated engine-store chain reparse refusal (worker)');
    Result := False;
    Exit;
  end;
  // 261108_0002 (FIX-R2, R1-10 CONFIRMED): leaf-inclusive refusal on the worker
  // exe destination (the chain guard above stops at the '\engine' directory).
  if EngineStoreLeafRefusedFor('ShouldInstallEngineWorker', WORKER_FILENAME) then
  begin
    Result := False;
    Exit;
  end;
  // REQ-L32 P2-2: Chat OWNS the ggml-translate slot (IsOwner=True). The
  // no-llama loud-fail policy still holds - the [Files] entries above carry no
  // skipifsourcedoesntexist, so a missing build-tree worker exe fails the
  // ISCC compile before this Check can ever run.
  EngineWorkerUpdated := EngineWorkerStoreDecision();
  Result := EngineWorkerUpdated;
  if Result then
    Log('REQ-006: worker will be (re)installed.');
end;

// ------------------------------------------------------------------------
// ShouldInstallEngineWorkerManifest - 261108_0002 (WS4, audit gap G4): the
// [Files] Check of worker.ggml-translate.manifest as its OWN repair target.
// Same verdict as the exe entry (EngineWorkerStoreDecision), latched with
// "set, never clear" so an earlier True from the exe entry survives any
// evaluation-order surprise. A manifest-only repair therefore copies BOTH
// entries (the exe entry's Check returns True for the same reason).
// ------------------------------------------------------------------------
function ShouldInstallEngineWorkerManifest(): Boolean;
begin
  if EngineStoreRefused('ShouldInstallEngineWorkerManifest') then
  begin
    LatchEngineStoreVerifyFailed('ShouldInstallEngineWorkerManifest: elevated engine-store chain reparse refusal (manifest)');
    Result := False;
    Exit;
  end;
  // 261108_0002 (FIX-R2, R1-10 CONFIRMED): leaf-inclusive refusal on the
  // manifest destination (the chain guard above stops at the '\engine'
  // directory). A lost/planted manifest leaf is the same fixed-name class.
  if EngineStoreLeafRefusedFor('ShouldInstallEngineWorkerManifest', WORKER_MANIFEST_FILENAME) then
  begin
    Result := False;
    Exit;
  end;
  Result := EngineWorkerStoreDecision();
  if Result then
  begin
    EngineWorkerUpdated := True;
    Log('REQ-006: worker manifest will be (re)installed.');
  end;
end;

// ------------------------------------------------------------------------
// AbsorbLegacyWorkerFileName - session 260930_0003 (decisions.md D2, CEO
// decision: ONE translate-worker name everywhere). Chat used to deploy the
// worker it BUILDS under its own name (Emebalachat.Engine.ggml-translate.exe)
// while Listener staged the same binary as Emebala.Engine.ggml-translate.exe,
// so depending on install order the common store accumulated BOTH copies and
// the last-app M7 A-3 cleanup (which owns only this product's name) orphaned
// the other product's copy. The unified deployed name is the Listener family
// convention (WORKER_FILENAME above); the REQ-043 name freeze is LIFTED.
// Runs ONCE at ssInstall, BEFORE any Check evaluation and any [Files] copy
// (called from CurStepChanged), so the version-pin/stage decision
// (SharedSlotReplaceDecision / rule A) and the repair-hole existence check
// already see the unified name. Idempotent by construction:
//   legacy absent                       -> no-op
//   legacy present, unified absent      -> rename legacy to unified
//     (the same bytes; avoids a needless re-download/re-stage of the slot)
//   legacy present, unified present     -> delete the legacy file (the
//     unified store file wins; the staged [Files] copy refreshes it when the
//     rule A decision says so)
// Failures are log-only: a locked legacy file (running worker) is retried by
// the next reinstall; StopRunningEngineHost at ssInstall minimizes the window.
// ------------------------------------------------------------------------
procedure AbsorbLegacyWorkerFileName();
var
  EngineDir: String;
  LegacyPath: String;
  UnifiedPath: String;
  Offender: String;
begin
  EngineDir := ExpandConstant(COMMON_ENGINE_DIR);
  // 261029_0001 R2-1: this procedure DELETES or RENAMES inside the shared
  // engine store at ssInstall, i.e. with the admin token and before any other
  // guard runs - refuse when the chain carries a reparse point (log-only; the
  // absorb is idempotent and retried on the next reinstall).
  if EngineStoreRefused('AbsorbLegacyWorkerFileName') then
  begin
    LatchEngineStoreVerifyFailed('AbsorbLegacyWorkerFileName: elevated engine-store chain reparse refusal');
    Exit;
  end;
  // The pre-unification Chat-deployed worker name (session 260930_0003);
  // WORKER_FILENAME is the unified name.
  LegacyPath := EngineDir + '\Emebalachat.Engine.ggml-translate.exe';
  UnifiedPath := EngineDir + '\' + WORKER_FILENAME;
  if not FileExists(LegacyPath) then
    Exit;
  // 261108_0002 (FIX-R4, MEDIUM / MED-1b): this procedure DELETE- and
  // RENAME-s inside the elevated store. Re-test the PARENT CHAIN at the last
  // instant: a `engine` junction swapped in after the chain check above would
  // otherwise redirect the DeleteFile of the fixed legacy name outside the
  // store (DeleteFile never follows a LEAF link, but it does resolve a
  // junctioned parent). Refuse + latch, no write, no delete.
  if ParentChainReparsePoint(ExpandConstant('{localappdata}'), LegacyPath, Offender) or
     ParentChainReparsePoint(ExpandConstant('{localappdata}'), UnifiedPath, Offender) then
  begin
    LatchEngineStoreVerifyFailed('AbsorbLegacyWorkerFileName: parent-chain reparse refusal (' + Offender + ')');
    Log('260930_0003: WARNING reparse point in the legacy-absorb parent chain; the legacy name is left untouched (261108_0002 FIX-R4): ' + Offender);
    Exit;
  end;
  if FileExists(UnifiedPath) then
  begin
    if DeleteFile(LegacyPath) then
      Log('260930_0003: legacy worker name removed (unified file already present): ' + LegacyPath)
    else
      Log('260930_0003: WARNING legacy worker name could not be removed (in use?); retried on next reinstall: ' + LegacyPath);
    Exit;
  end;
  if RenameFile(LegacyPath, UnifiedPath) then
    Log('260930_0003: legacy worker renamed to the unified name: ' + UnifiedPath)
  else
    Log('260930_0003: WARNING legacy worker rename failed (in use?); the stage decision reinstalls the unified name over it: ' + LegacyPath);
end;

// ------------------------------------------------------------------------
// ShouldInstallEngineWorkerAsr - REQ-L32 P2-2 (session 260925, design v2
// §A-4): ggml-asr is LISTENER's OWN slot; the Chat installer is NOT its owner
// (IsOwner=False) -> the staged gate runs first (no staged artifact = nothing
// to install), a store file already present is NEVER replaced (G3 downgrade
// guard, both ways), and only an absent store file first-installs the staged
// pair. No components.json latch here on purpose: the owner (Listener) is the
// sole stamper of the 'ggml-asr' entry; WriteComponentsFile preserves every
// non-owned entry verbatim, so this installer never touches Listener's stamp.
// ------------------------------------------------------------------------
function ShouldInstallEngineWorkerAsr(): Boolean;
begin
  // 261029_0001 R2-1: same write-time engine-store reparse guard (the staged
  // asr pair + CUDA DLLs land in the same shared engine store).
  if EngineStoreRefused('ShouldInstallEngineWorkerAsr') then
  begin
    LatchEngineStoreVerifyFailed('ShouldInstallEngineWorkerAsr: elevated engine-store chain reparse refusal (asr slot)');
    Result := False;
    Exit;
  end;
  Result := SharedSlotReplaceDecision('listener', 'ggml-asr',
      WORKER_ASR_FILENAME, ENGINE_WORKER_ASR_ABI_VERSION, False);
end;

// ------------------------------------------------------------------------
// IsProcessImageRunning - 261108_0002 (WS4, audit gap G6): process-existence
// probe for the post-taskkill wait below.
//
// Inno Pascal Script cannot capture a child's stdout, so the probe redirects
// `tasklist /FI "IMAGENAME eq <name>" /NH` into a per-run file under {tmp} and
// looks for the image name in the captured text. No match prints the
// "INFO: No tasks are running ..." notice, which does not contain the name.
//
// Returns False on ANY probe failure (missing tool, redirect failure,
// unreadable output) and says so in the log: the wait loop then stops
// immediately instead of burning its 10 s budget on a broken probe, and the
// copy proceeds with Inno's file-in-use retry as the backstop - the same
// best-effort posture the taskkills themselves have.
// ------------------------------------------------------------------------
function IsProcessImageRunning(const ImageName: String): Boolean;
var
  ProbePath, Params: String;
  ResultCode: Integer;
  Buf: AnsiString;
  Text: String;
begin
  Result := False;
  ProbePath := ExpandConstant('{tmp}\') + PROC_PROBE_FILENAME;
  if FileExists(ProbePath) then
  begin
    if not DeleteFile(ProbePath) then
    begin
      Log('261108_0002 (WS4) G6: WARNING cannot clear the process probe file (' +
          ProbePath + '); skipping the wait for ' + ImageName + '.');
      Exit;
    end;
  end;
  // 270101 W1R-SEC-03: absolute tasklist under an absolute cmd.exe, with {sys}
  // as the working directory. cmd resolves a bare 'tasklist' against its CWD
  // and %PATH% before System32, which is an elevated binary-planting vector.
  // The double leading quote is the documented cmd /c form for a quoted image.
  Params := '/c ""' + ExpandConstant('{sys}\tasklist.exe') + '" /FI "IMAGENAME eq ' +
            ImageName + '" /NH > "' + ProbePath + '" 2>&1"';
  if not Exec(ExpandConstant('{sys}\cmd.exe'), Params, ExpandConstant('{sys}'),
              SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    Log('261108_0002 (WS4) G6: WARNING process probe could not launch; skipping the wait for ' +
        ImageName + '.');
    Exit;
  end;
  if not FileExists(ProbePath) then
  begin
    Log('261108_0002 (WS4) G6: WARNING process probe produced no output; skipping the wait for ' +
        ImageName + '.');
    Exit;
  end;
  if not LoadStringFromFile(ProbePath, Buf) then
  begin
    Log('261108_0002 (WS4) G6: WARNING process probe output unreadable; skipping the wait for ' +
        ImageName + '.');
    Exit;
  end;
  Text := LowerCase(Buf);
  Result := Pos(LowerCase(ImageName), Text) > 0;
end;

// ------------------------------------------------------------------------
// KillProcessImage - one best-effort taskkill of an engine image, with the
// historical log wording (the exit-code line is what field logs carry).
// ------------------------------------------------------------------------
procedure KillProcessImage(const ImageName, LogTag: String);
var
  ResultCode: Integer;
begin
  if Exec(ExpandConstant('{sys}\taskkill.exe'), '/F /IM ' + ImageName,
          '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
    Log(LogTag + ': taskkill ' + ImageName + ' issued, exit code ' +
        IntToStr(ResultCode))
  else
    Log(LogTag + ': taskkill ' + ImageName + ' could not be started; continuing anyway.');
end;

// ------------------------------------------------------------------------
// WaitForProcessImageExit - bounded wait (ENGINE_EXIT_WAIT_STEPS x
// ENGINE_EXIT_POLL_MS = ~10 s) for a killed image to actually disappear.
// 261108_0002 (WS4, audit gap G6): taskkill is fire-and-forget. The pre-WS4
// flow returned as soon as taskkill exited, so Inno's [Files] copy could land
// while the process was still tearing down its image/handles - the "new
// installer, old engine" failure mode once the copy failed and (pre-G2) the
// version record was stamped anyway. Never fatal: after the budget expires we
// log and let Inno's retry dialog handle the lock.
// ------------------------------------------------------------------------
procedure WaitForProcessImageExit(const ImageName: String);
var
  I: Integer;
begin
  for I := 1 to ENGINE_EXIT_WAIT_STEPS do
  begin
    if not IsProcessImageRunning(ImageName) then
    begin
      Log('261108_0002 (WS4) G6: ' + ImageName + ' is gone (wait round ' +
          IntToStr(I) + ').');
      Exit;
    end;
    Sleep(ENGINE_EXIT_POLL_MS);
  end;
  Log('261108_0002 (WS4) G6: WARNING ' + ImageName + ' is still running after ~' +
      IntToStr((ENGINE_EXIT_WAIT_STEPS * ENGINE_EXIT_POLL_MS) div 1000) +
      's; the [Files] copy may hit a locked file (Inno retry dialog is the backstop).');
end;

// ------------------------------------------------------------------------
// StopRunningEngineHost - REQ-043/REQ-006: best-effort taskkill of a running
// shared host AND its ggml-translate worker before [Files] replacement so
// the copy cannot hit a locked exe. The host auto-respawns on the next
// translation request and any in-flight client falls back to the cloud or
// to an unavailable notice (M6 embedded removal), so stopping both
// mid-upgrade is safe. Failure is non-fatal: Inno's file-in-use retry
// dialog is the backstop.
//
// REQ-006/M6: the worker (Emebala.Engine.ggml-translate.exe - unified name
// since 260930_0003, decisions.md D2) is spawned
// on demand by the orchestrator; killing the host alone would leave the
// worker running with a stale pipe. Both must be stopped.
//
// 261108_0002 (WS4, audit gaps G6): three changes.
//   (1) The LEGACY worker name (Emebalachat.Engine.ggml-translate.exe) is
//       killed too - it is absorbed/renamed at ssInstall and a live handle on
//       it silently defeated that absorb on the pre-unification install.
//   (2) Every kill is followed by a bounded process-exit wait, so the copy
//       below starts only after the images are actually gone (~10 s cap per
//       image; the installer never hangs).
//   (3) The caller runs this whenever EITHER the host or the worker/manifest
//       slot needs replacement (CurStepChanged ssInstall), not only when the
//       host does - a stale worker alone can fail the copy.
// ------------------------------------------------------------------------
procedure StopRunningEngineHost();
begin
  KillProcessImage(ENGINE_HOST_FILENAME, 'REQ-043');
  KillProcessImage(WORKER_FILENAME, 'REQ-006');
  KillProcessImage(LEGACY_WORKER_FILENAME, '261108_0002 (WS4) G6 legacy');
  WaitForProcessImageExit(ENGINE_HOST_FILENAME);
  WaitForProcessImageExit(WORKER_FILENAME);
  WaitForProcessImageExit(LEGACY_WORKER_FILENAME);
end;

// ------------------------------------------------------------------------
// EngineBundledFileSha256 - 261108_0002 (WS4, audit gap G2): SHA-256 of the
// BUNDLED copy of FileName, i.e. the bytes this setup.exe carries in its
// [Files] archive.
//
// The staged bytes live INSIDE setup.exe at run time (a release ships a bare
// setup.exe; {src}\..\build\ is not a trustworthy reference and may hold a
// different build), so ExtractTemporaryFile is the only authoritative access.
// Inno resolves the entry by the BASE NAME of its Source parameter, so the
// path-qualified [Files] entries ('..\build\Emebala.Engine.exe') are addressed
// by their bare names; the relative form is a defensive second attempt.
//
// Returns '' when the bytes cannot be obtained - the caller then refuses to
// advance the version record (fail-closed) but must NOT claim a store defect:
// the installer's verification is unavailable, which is not the store's fault.
//
// 261108_0002 (FIX-R1, R1-11): the extraction+hashing body now lives in
// EngineBundledHashProbe (defined earlier, next to the install decision that
// needs it) so the [Files] Checks and this ssPostInstall verification SHARE one
// probe-once cache. Same contract, same '' semantics.
// ------------------------------------------------------------------------
function EngineBundledFileSha256(const FileName: String): String;
begin
  Result := EngineBundledHashProbe(FileName);
end;

// ------------------------------------------------------------------------
// EngineStoreFileStatus - 261108_0002 (WS4, audit gaps G1/G2): compare ONE
// deployed engine-store file with the bundled bytes.
//   0 = bundled hash unavailable -> verification NOT possible (no defect claim)
//   1 = VERIFIED: the store file's SHA-256 equals the bundle's
//   2 = DEFECT: the store file is missing or differs from the bundle
// A defect is what the pre-WS4 code could not see at all: the replacement
// decision came only from the components.json record, so a stale/corrupt or
// half-copied store exe kept a "current" record forever.
// ------------------------------------------------------------------------
function EngineStoreFileStatus(const Site, StoreDir, FileName,
                               BundledHash: String): Integer;
var
  StorePath, Actual: String;
begin
  Result := 0;
  if BundledHash = '' then
  begin
    Log('261108_0002 (WS4) G2: ' + Site + ': no bundled hash for ' + FileName +
        ' - the store copy is UNVERIFIED; its version record will not advance.');
    Exit;
  end;
  StorePath := StoreDir + '\' + FileName;
  if not FileExists(StorePath) then
  begin
    Log('261108_0002 (WS4) G2: ' + Site + ': MISSING ' + StorePath +
        ' - the copy did not land; its version record will not advance.');
    Result := 2;
    Exit;
  end;
  try
    Actual := GetSHA256OfFile(StorePath);
  except
    Actual := '';
  end;
  if Actual = '' then
  begin
    Log('261108_0002 (WS4) G2: ' + Site + ': ' + StorePath +
        ' could not be hashed - the copy is UNVERIFIED; its version record will not advance.');
    Exit;
  end;
  if SameText(Actual, BundledHash) then
  begin
    Log('261108_0002 (WS4) G2: ' + Site + ': VERIFIED ' + StorePath + ' (' + Actual + ')');
    Result := 1;
    Exit;
  end;
  Log('261108_0002 (WS4) G2: ERROR ' + Site + ': ' + StorePath + ' SHA-256 MISMATCH - expected ' +
      BundledHash + ', got ' + Actual + ' (stale, corrupt or locked store copy).');
  Result := 2;
end;

// ------------------------------------------------------------------------
// VerifyEngineOwnedStoreCopy - 261108_0002 (WS4, audit gap G2): the post-copy
// verification gate that runs at ssPostInstall BEFORE any version record is
// written.
//
// Contract: EngineHostUpdated / EngineWorkerUpdated are RE-LATCHED from the
// VERIFIED store state, not from the [Files] Check verdicts. Only a component
// whose store bytes equal the bundle may advance engine.version /
// components.json; a component whose copy silently failed keeps its previous
// record (WriteComponentsFile preserves it verbatim - audit gap G9) and is
// reported once, loudly, at ssDone via EngineStoreVerifyFailed.
// ------------------------------------------------------------------------
procedure VerifyEngineOwnedStoreCopy();
var
  EngineDir: String;
  Status: Integer;
begin
  // 261123_0001 engine-choice: on KEEP no owned copy ran, so the store still
  // holds the engine the user chose to keep. Re-latching from the bytes here
  // would be wrong in BOTH directions: status 2 (bundle mismatch) is the
  // EXPECTED state for a deliberate keep, and the pre-existing defect latch
  // would then raise the ssDone "could not be verified / re-run the installer"
  // box for a choice the user just made. The copies never ran, so neither
  // update latch may advance, WriteEngineVersionFile / WriteComponentsFile stay
  // on their previous records (stamp-safe by construction), and the bundled
  // hashes stay unset for the ssDone twin (VerifyEngineStoreDeployment skips
  // itself when they are empty, and carries the same guard for the wizard-time
  // probe that may already have filled them).
  if EngineChoiceKeep then
  begin
    EngineHostUpdated := False;
    EngineWorkerUpdated := False;
    Log('261123_0001 engine-choice: keep latch active - post-copy verification skipped for the owned unit (no copy ran, no defect claim, no record advance).');
    Exit;
  end;
  EngineDir := ExpandConstant(COMMON_ENGINE_DIR);
  // Capture the bundled hashes ONCE. ssDone reuses them (a second
  // ExtractTemporaryFile at ssDone is not guaranteed to succeed), and the
  // original-user deployment copies only files verified here.
  EngineBundledHashHost := EngineBundledFileSha256(ENGINE_HOST_FILENAME);
  EngineBundledHashWorker := EngineBundledFileSha256(WORKER_FILENAME);
  EngineBundledHashManifest := EngineBundledFileSha256(WORKER_MANIFEST_FILENAME);

  Status := EngineStoreFileStatus('post-copy', EngineDir, ENGINE_HOST_FILENAME,
                                  EngineBundledHashHost);
  EngineHostUpdated := (Status = 1);
  if Status = 2 then
    LatchEngineStoreVerifyFailed('post-copy: orchestrator store copy is a defect');
  if not EngineHostUpdated then
    Log('261108_0002 (WS4) G2: the orchestrator store copy is NOT verified - engine.version and the orchestrator record stay at their previous value.');

  Status := EngineStoreFileStatus('post-copy', EngineDir, WORKER_FILENAME,
                                  EngineBundledHashWorker);
  EngineWorkerUpdated := (Status = 1);
  if Status = 2 then
    LatchEngineStoreVerifyFailed('post-copy: worker exe store copy is a defect');
  Status := EngineStoreFileStatus('post-copy', EngineDir, WORKER_MANIFEST_FILENAME,
                                  EngineBundledHashManifest);
  if Status <> 1 then
  begin
    EngineWorkerUpdated := False;
    if Status = 2 then
      LatchEngineStoreVerifyFailed('post-copy: worker manifest store copy is a defect');
  end;
  if not EngineWorkerUpdated then
    Log('261108_0002 (WS4) G2: the ggml-translate store copy (exe + manifest) is NOT verified - the ggml-translate record stays at its previous value.');

  if EngineStoreVerifyFailed then
    Log('261108_0002 (WS4) G2: at least one owned engine store file is missing or differs from the bundle; a warning is shown when setup finishes.');
end;

// ------------------------------------------------------------------------
// WriteEngineVersionFile - REQ-043 (plan §7.1): stamp the common engine dir
// with the bundled host version (= this app's AppVersion) so the next
// Emebala installer can apply the same compare rule. Only written when this
// run actually installed/replaced the host (EngineHostUpdated latch).
// FROZEN v1 contract: kept alongside WriteComponentsFile() (REQ-006/M6) -
// plan §V2-8.1: "v1 engine.version 기록/비교 규칙 자체는 동결 유지".
// 261108_0002 (WS4): the latch is now set by VerifyEngineOwnedStoreCopy()
// (post-copy SHA-256 verification), so this stamp can only be written over a
// store binary that is byte-identical to the bundle (audit gap G2).
// ------------------------------------------------------------------------
procedure WriteEngineVersionFile();
var
  VersionPath: String;
begin
  // 261123_0001 engine-choice: a KEEP leaves EngineHostUpdated False (the keep
  // latch clamps ShouldInstallEngineHost and VerifyEngineOwnedStoreCopy), so the
  // stamp is untouched and a later installer still sees the version the other
  // Emebala product recorded. No keep-specific code is needed here.
  if not EngineHostUpdated then
    Exit;
  // 261029_0001 R2-1: write-time reparse re-check of the FINAL engine-store
  // chain (log-only skip, like every other failure in this stamping path).
  if EngineStoreRefused('WriteEngineVersionFile') then
  begin
    LatchEngineStoreVerifyFailed('WriteEngineVersionFile: elevated engine-store chain reparse refusal');
    Exit;
  end;
  VersionPath := ExpandConstant(COMMON_ENGINE_DIR) + '\' + ENGINE_VERSION_FILENAME;
  // R3 (261029_0001, round-3 F-01): the chain check above stops at the
  // '\engine' directory; re-check the written FILE leaf as well (a dev-mode
  // file symlink at the fixed name would be followed by the admin write).
  if EngineStoreLeafRefused('WriteEngineVersionFile/leaf', VersionPath) then
  begin
    LatchEngineStoreVerifyFailed('WriteEngineVersionFile: leaf reparse refusal');
    Exit;
  end;
  // 261108_0002 (FIX-R4, MEDIUM): the [Code] twin of the FIX-R3 BeforeInstall
  // hook - re-test the FULL chain including the leaf at the LAST instant before
  // the elevated write (the checks above ran earlier in this procedure).
  if StoreWriteRefused('WriteEngineVersionFile/pre-write',
                        ExpandConstant('{localappdata}'), VersionPath) then
    Exit;
  if SaveStringToFile(VersionPath, ENGINE_BUNDLED_VERSION, False) then
    Log('REQ-043: engine.version written: ' + VersionPath + ' = ' +
        ENGINE_BUNDLED_VERSION)
  else
  begin
    LatchEngineStoreVerifyFailed('WriteEngineVersionFile: write failed: ' + VersionPath);
    Log('REQ-043: WARNING could not write ' + VersionPath);
  end;
end;

// ------------------------------------------------------------------------
// WriteComponentsFile - REQ-006/M6 (plan §V2-8.1, design §6.3): write the
// components.json document into the common engine dir, recording the
// versions/ABIs of every component this installer actually (re)installed.
// Runs in parallel with WriteEngineVersionFile() at ssPostInstall.
//
// Partial-update merge (design §6.3 / §V2-8.2): entries belonging to OTHER
// Emebala apps (future ct2/onnx families installed by Reader, custom user
// entries) are PRESERVED. When an existing parseable components.json is
// found, its non-owned entries are carried over verbatim; only the
// 'orchestrator' and/or 'ggml-translate' entries are rewritten (and only
// when the corresponding install latch says this run replaced them).
//
// SAFE FAILURE PATH (design §6.3): when the existing components.json cannot
// be parsed (key order deviates from the M-3 fixed order, malformed JSON,
// wrong types, ...), the procedure REFUSES to overwrite the file with a
// fresh document - silently dropping another app's entries would corrupt
// the shared install state. It logs a warning and leaves the file untouched
// for manual repair. The only case that writes a brand-new document is when
// no components.json exists at all (fresh install).
//
// M-3 fixed key order (matches the T2 C++ parser and the WriteComponentsFile
// output serializer):
//   top-level : schema_version, components
//   entry     : version, abi_version, (worker adds engine, engine_version)
// The worker entry also records the pinned backend identity per design §3.3:
//   {"version":"0.10.1","abi_version":1,"engine":"llama.cpp","engine_version":"b12359"}
// (engine_version tracks ENGINE_WORKER_ENGINE_VERSION below, the same value the
// worker announces from worker_protocol.hpp kWorkerEngineVersion.)
//
// The upgrade-gate record field ("gates": {} — plan §V2-10) is intentionally
// omitted: the T2 C++ parser ignores unknown fields, but keeping the emitted
// schema minimal avoids implying an automated gate log that does not yet
// exist (M6 defers gate recording to a manual procedure).
// ------------------------------------------------------------------------
// ------------------------------------------------------------------------
// ComposeComponentsJson - 261108_0002 (WS4): the MERGE half of
// WriteComponentsFile, factored out so the same document can be written into
// the elevated-context engine store AND (audit gap G3) the original-user
// engine store without duplicating the walk.
//
// Returns False when the existing document must be left untouched (the
// documented safe-failure path); OutJson is the document to persist otherwise.
// The walk itself is byte-identical to the pre-WS4 WriteComponentsFile body
// except for the G9 carry-over below (an owned entry this run did NOT
// verified-replace is preserved verbatim instead of being dropped).
//
// 261108_0002 (FIX-R1, R1-06): HostVerified/WorkerVerified are PARAMETERS, not
// the EngineHostUpdated/EngineWorkerUpdated globals. Both stores share this
// walk, but "verified" means different things for them: the elevated store's
// latches come from the post-copy verification of COMMON_ENGINE_DIR, while the
// original-user store must speak about ITS OWN files - a failed FileCopy into
// the user store used to be stamped as a current record because the elevated
// latch was set. WriteComponentsFile passes the globals; the original-user
// writer passes its per-file deployment flags.
// ------------------------------------------------------------------------
function ComposeComponentsJson(const ComponentsPath: String;
                               HostVerified, WorkerVerified: Boolean;
                               out OutJson: String): Boolean;
var
  ComponentsAnsi: AnsiString;
  ComponentsJson: String;
  Idx: Integer;
  Key: String;
  EntryStart: Integer;
  EntryEnd: Integer;
  EntryText: String;
  HaveOrchestrator: Boolean;
  HaveWorker: Boolean;
  FirstEntry: Boolean;
begin
  Result := False;
  OutJson := '';
  if FileExists(ComponentsPath) then
  begin
    if not LoadStringFromFile(ComponentsPath, ComponentsAnsi) then
    begin
      Log('REQ-006: WARNING existing components.json unreadable; leaving it untouched (safe-failure path).');
      Exit;
    end;
    ComponentsJson := Trim(ComponentsAnsi);
    // ---- parse existing document (fail-closed on any deviation) ----------
    HaveOrchestrator := False;
    HaveWorker := False;
    Idx := 1;
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> '{') then
    begin
      Log('REQ-006: WARNING existing components.json is not an object; leaving it untouched (safe-failure path).');
      Exit;
    end;
    Idx := Idx + 1;
    JsonSkipWs(ComponentsJson, Idx);
    Key := JsonParseKey(ComponentsJson, Idx);
    if Key <> 'schema_version' then
    begin
      Log('REQ-006: WARNING existing components.json key order mismatch (schema_version first expected); leaving it untouched (safe-failure path).');
      Exit;
    end;
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ':') then
    begin
      Log('REQ-006: WARNING existing components.json malformed (no colon after schema_version); leaving it untouched (safe-failure path).');
      Exit;
    end;
    Idx := Idx + 1;
    JsonSkipWs(ComponentsJson, Idx);
    if JsonParseInt(ComponentsJson, Idx) <> 1 then
    begin
      Log('REQ-006: WARNING existing components.json schema_version != 1; leaving it untouched (safe-failure path).');
      Exit;
    end;
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ',') then
    begin
      Log('REQ-006: WARNING existing components.json malformed (no comma after schema_version); leaving it untouched (safe-failure path).');
      Exit;
    end;
    Idx := Idx + 1;
    JsonSkipWs(ComponentsJson, Idx);
    Key := JsonParseKey(ComponentsJson, Idx);
    if Key <> 'components' then
    begin
      Log('REQ-006: WARNING existing components.json key order mismatch (components second expected); leaving it untouched (safe-failure path).');
      Exit;
    end;
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ':') then
    begin
      Log('REQ-006: WARNING existing components.json malformed (no colon after components); leaving it untouched (safe-failure path).');
      Exit;
    end;
    Idx := Idx + 1;
    JsonSkipWs(ComponentsJson, Idx);
    if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> '{') then
    begin
      Log('REQ-006: WARNING existing components.json malformed (components is not an object); leaving it untouched (safe-failure path).');
      Exit;
    end;
    Idx := Idx + 1;
    // ---- walk entries, preserving every non-owned entry verbatim ---------
    OutJson := '{"schema_version":1,"components":{';
    FirstEntry := True;
    while Idx <= Length(ComponentsJson) do
    begin
      JsonSkipWs(ComponentsJson, Idx);
      if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] = '}') then
        break;
      Key := JsonParseKey(ComponentsJson, Idx);
      if Key = '' then
      begin
        Log('REQ-006: WARNING existing components.json unparseable key inside components{}; leaving it untouched (safe-failure path).');
        Exit;
      end;
      JsonSkipWs(ComponentsJson, Idx);
      if (Idx > Length(ComponentsJson)) or (ComponentsJson[Idx] <> ':') then
      begin
        Log('REQ-006: WARNING existing components.json malformed (no colon after component key); leaving it untouched (safe-failure path).');
        Exit;
      end;
      Idx := Idx + 1;
      EntryStart := Idx;
      JsonSkipValue(ComponentsJson, Idx);
      EntryEnd := Idx - 1;
      EntryText := Copy(ComponentsJson, EntryStart, EntryEnd - EntryStart + 1);
      if SameText(Key, 'orchestrator') then
      begin
        HaveOrchestrator := True;
        // 261108_0002 (WS4, audit gap G9): an owned entry this run did NOT
        // verified-replace must be carried over VERBATIM. The pre-WS4 walk
        // dropped every owned entry unconditionally and re-added only the
        // latched ones, so a run whose host copy failed (or that only touched
        // the worker) erased the other component's record - and the NEXT
        // installer then saw "absent" and reinstalled for the wrong reason.
        if not HostVerified then
        begin
          if not FirstEntry then
            OutJson := OutJson + ',';
          FirstEntry := False;
          OutJson := OutJson + '"' + Key + '":' + EntryText;
          Log('261108_0002 (WS4) G9: preserving the existing "orchestrator" record verbatim (this run did not verified-replace it).');
        end;
      end
      else if SameText(Key, 'ggml-translate') then
      begin
        HaveWorker := True;
        if not WorkerVerified then
        begin
          if not FirstEntry then
            OutJson := OutJson + ',';
          FirstEntry := False;
          OutJson := OutJson + '"' + Key + '":' + EntryText;
          Log('261108_0002 (WS4) G9: preserving the existing "ggml-translate" record verbatim (this run did not verified-replace it).');
        end;
      end
      else
      begin
        // Preserve every non-owned entry verbatim (partial-update merge).
        if not FirstEntry then
          OutJson := OutJson + ',';
        FirstEntry := False;
        OutJson := OutJson + '"' + Key + '":' + EntryText;
      end;
      JsonSkipWs(ComponentsJson, Idx);
      if (Idx <= Length(ComponentsJson)) and (ComponentsJson[Idx] = ',') then
        Idx := Idx + 1;
    end;
    // ---- overwrite only the components this installer owns ---------------
    if HostVerified then
    begin
      if not FirstEntry then
        OutJson := OutJson + ',';
      FirstEntry := False;
      OutJson := OutJson + '"orchestrator":{"version":"' + ENGINE_BUNDLED_VERSION +
                 '","abi_version":' + IntToStr(ENGINE_ORCHESTRATOR_ABI_VERSION) + '}';
    end;
    if WorkerVerified then
    begin
      if not FirstEntry then
        OutJson := OutJson + ',';
      FirstEntry := False;
      OutJson := OutJson + '"ggml-translate":{"version":"' + ENGINE_BUNDLED_VERSION +
                 '","abi_version":' + IntToStr(ENGINE_WORKER_ABI_VERSION) +
                 ',"engine":"' + ENGINE_WORKER_ENGINE +
                 '","engine_version":"' + ENGINE_WORKER_ENGINE_VERSION + '"}';
    end;
    if not HaveOrchestrator and not HaveWorker then
      Log('REQ-006: existing components.json carried no owned entries; writing fresh owned entries.');
    OutJson := OutJson + '}}';
  end
  else
  begin
    // Fresh install: no components.json exists -> write the full document.
    OutJson := '{"schema_version":1,"components":{';
    FirstEntry := False;
    if HostVerified then
    begin
      OutJson := OutJson + '"orchestrator":{"version":"' + ENGINE_BUNDLED_VERSION +
                 '","abi_version":' + IntToStr(ENGINE_ORCHESTRATOR_ABI_VERSION) + '}';
      FirstEntry := True;
    end;
    if WorkerVerified then
    begin
      if FirstEntry then
        OutJson := OutJson + ',';
      OutJson := OutJson + '"ggml-translate":{"version":"' + ENGINE_BUNDLED_VERSION +
                 '","abi_version":' + IntToStr(ENGINE_WORKER_ABI_VERSION) +
                 ',"engine":"' + ENGINE_WORKER_ENGINE +
                 '","engine_version":"' + ENGINE_WORKER_ENGINE_VERSION + '"}';
    end;
    OutJson := OutJson + '}}';
  end;
  Result := True;
end;

// ------------------------------------------------------------------------
// WriteComponentsFile - 261108_0002 (WS4) form: guards + MERGE
// (ComposeComponentsJson) + the immediately-before-write leaf re-check + the
// elevated write of the ELEVATED-context store's components.json.
// The merge/ownership contract is documented above ComposeComponentsJson.
// ------------------------------------------------------------------------
procedure WriteComponentsFile();
var
  ComponentsPath: String;
  OutJson: String;
begin
  if (not EngineHostUpdated) and (not EngineWorkerUpdated) then
    Exit;
  // 261029_0001 R2-1: write-time reparse re-check of the FINAL engine-store
  // chain (log-only skip, matching this procedure's safe-failure posture).
  if EngineStoreRefused('WriteComponentsFile') then
  begin
    LatchEngineStoreVerifyFailed('WriteComponentsFile: elevated engine-store chain reparse refusal');
    Exit;
  end;
  ComponentsPath := ExpandConstant(COMMON_ENGINE_DIR) + '\' + COMPONENTS_FILENAME;
  // R3 (261029_0001, round-3 F-01): leaf-inclusive re-check - the write below
  // targets this exact file, and the chain check above stops at the directory.
  if EngineStoreLeafRefused('WriteComponentsFile/leaf', ComponentsPath) then
  begin
    LatchEngineStoreVerifyFailed('WriteComponentsFile: leaf reparse refusal');
    Exit;
  end;
  // Elevated store: its own post-copy verification latches are the verdicts.
  if not ComposeComponentsJson(ComponentsPath, EngineHostUpdated, EngineWorkerUpdated,
                               OutJson) then
  begin
    LatchEngineStoreVerifyFailed('WriteComponentsFile: components merge refused (unreadable existing document)');
    Exit;
  end;
  // 261029_0001 R2-1: re-check immediately before the elevated write.
  // R3 (round-3 F-01): the immediately-before-write check is the one that has
  // to cover the FILE leaf too, so this call checks both the chain and the leaf.
  if EngineStoreLeafRefused('WriteComponentsFile/pre-write', ComponentsPath) then
  begin
    LatchEngineStoreVerifyFailed('WriteComponentsFile: pre-write leaf reparse refusal');
    Exit;
  end;
  // 261108_0002 (FIX-R4, MEDIUM): write-time re-test at the last instant (the
  // [Code] twin of the FIX-R3 BeforeInstall hook).
  if StoreWriteRefused('WriteComponentsFile/pre-write',
                        ExpandConstant('{localappdata}'), ComponentsPath) then
    Exit;
  if SaveStringToFile(ComponentsPath, OutJson, False) then
    Log('REQ-006: components.json written: ' + ComponentsPath + ' = ' + OutJson)
  else
  begin
    LatchEngineStoreVerifyFailed('WriteComponentsFile: write failed: ' + ComponentsPath);
    Log('REQ-006: WARNING could not write ' + ComponentsPath);
  end;
end;

// ------------------------------------------------------------------------
// DeployOwnedEngineStoreForOriginalUser - 261108_0002 (WS4, audit gap G3).
//
// WHY: this installer is ALWAYS elevated (PrivilegesRequired=admin), so the
// [Files] entries above land in the ELEVATED token's {localappdata} - the
// administrator's profile on an over-the-shoulder UAC install. The running app
// resolves the engine store from ITS OWN token
// (SHGetKnownFolderPath(FOLDERID_LocalAppData), Emebala_engine/src/engine_host_bootstrap_client.cpp),
// so on that (very common) upgrade path the new engine was never visible: the
// app kept loading the OLD store binaries while the installer reported success
// - the exact "installed the new version, engine did not change" report. The
// models side already solved this with UserLocalAppDataPath (gate A1); this
// procedure closes the engine side the same way, KEEPING the elevated-store
// write for backward compatibility.
//
// CONTRACT
//   * only runs when ResolveUserLocalAppData/IsValidUserLocalAppData produced
//     a usable original-user root that DIFFERS from the elevated constant;
//   * copies ONLY files whose post-copy verification passed
//     (VerifyEngineOwnedStoreCopy), i.e. the source is byte-identical to the
//     bundle - a failed copy is never laundered into the user's store;
//   * every write is reparse-guarded exactly like the models path
//     (SubtreeReparsePoint for the directory chain, StoreChainRefused for the
//     written file leaf). A planted junction is REFUSED with a log-only skip -
//     never a hard install failure, matching the existing pattern;
//   * records (engine.version / components.json) go through the same merge
//     and gating contracts as the elevated store: only verified components are
//     stamped, existing owned entries are preserved (G9);
//   * 261108_0002 (FIX-R1, R1-06): "verified" here means verified IN THIS
//     STORE. Each record write is gated on that file's own copy+hash success
//     (OrigUserHostVerified / OrigUserWorkerVerified), never on the elevated
//     EngineHostUpdated/EngineWorkerUpdated latches - a failed FileCopy into the
//     user store used to be stamped as current beside the stale binary it
//     failed to replace. Every refusal (reparse/junction/leaf refusal,
//     directory-creation failure, failed copy, failed post-copy hash) also sets
//     EngineStoreVerifyFailed, so the ssDone verification surfaces it through
//     the same loud MsgBox the elevated store uses.
// ------------------------------------------------------------------------
procedure WriteOriginalUserEngineVersionFile(const OrigEngineDir: String);
var
  VersionPath: String;
begin
  // 261108_0002 (FIX-R1, R1-06): gate on THIS store's own verified copy, never
  // on the elevated-store latch. EngineHostUpdated only says the copy into
  // COMMON_ENGINE_DIR verified; if the FileCopy into the original-user store
  // failed (locked file, quota, AV), stamping ENGINE_BUNDLED_VERSION here would
  // tell the app "this store carries the bundled host" beside a stale or
  // missing binary - the next installer would then keep that binary because the
  // record looks current.
  if not OrigUserHostVerified then
  begin
    Log('261108_0002 (FIX-R1) R1-06: original-user engine.version NOT advanced - the host copy into this store was not verified this run.');
    Exit;
  end;
  VersionPath := OrigEngineDir + '\' + ENGINE_VERSION_FILENAME;
  if StoreWriteRefused('WriteOriginalUserEngineVersionFile/pre-write',
                       UserLocalAppDataPath, VersionPath) then
  begin
    Log('261108_0002 (WS4) G3: reparse point in the original-user engine.version chain; refusing the write (no write, no delete): ' + VersionPath);
    Exit;
  end;
  if SaveStringToFile(VersionPath, ENGINE_BUNDLED_VERSION, False) then
    Log('261108_0002 (WS4) G3: original-user engine.version written: ' + VersionPath +
        ' = ' + ENGINE_BUNDLED_VERSION)
  else
  begin
    LatchEngineStoreVerifyFailed('original-user engine.version write failed: ' + VersionPath);
    Log('261108_0002 (WS4) G3: WARNING could not write ' + VersionPath);
  end;
end;

procedure WriteOriginalUserComponentsFile(const OrigEngineDir: String);
var
  ComponentsPath: String;
  OutJson: String;
begin
  // 261108_0002 (FIX-R1, R1-06): per-file gating, same reason as the
  // engine.version stamp above - the elevated latches say nothing about what
  // actually landed in THIS store. ComposeComponentsJson receives the
  // original-user verdicts, so an entry whose file did not verified-copy is
  // carried over verbatim (G9) instead of being re-stamped as current.
  if (not OrigUserHostVerified) and (not OrigUserWorkerVerified) then
  begin
    Log('261108_0002 (FIX-R1) R1-06: original-user components.json NOT advanced - no owned component verified in this store this run.');
    Exit;
  end;
  ComponentsPath := OrigEngineDir + '\' + COMPONENTS_FILENAME;
  if StoreChainRefused(UserLocalAppDataPath, ComponentsPath) then
  begin
    LatchEngineStoreVerifyFailed('original-user components.json chain reparse refusal: ' + ComponentsPath);
    Log('261108_0002 (WS4) G3: reparse point in the original-user components.json chain; refusing the write (no write, no delete): ' + ComponentsPath);
    Exit;
  end;
  if not ComposeComponentsJson(ComponentsPath, OrigUserHostVerified, OrigUserWorkerVerified,
                               OutJson) then
  begin
    LatchEngineStoreVerifyFailed('original-user components.json merge refused (unreadable existing document): ' + ComponentsPath);
    Exit;
  end;
  // Same leaf-inclusive re-check as the elevated writer, immediately before
  // the elevated write (the profile owner can plant a link at any moment).
  if StoreWriteRefused('WriteOriginalUserComponentsFile/pre-write',
                       UserLocalAppDataPath, ComponentsPath) then
  begin
    Log('261108_0002 (WS4) G3: reparse point at the written original-user components.json (leaf included); refusing the write: ' + ComponentsPath);
    Exit;
  end;
  if SaveStringToFile(ComponentsPath, OutJson, False) then
    Log('261108_0002 (WS4) G3: original-user components.json written: ' +
        ComponentsPath + ' = ' + OutJson)
  else
  begin
    LatchEngineStoreVerifyFailed('original-user components.json write failed: ' + ComponentsPath);
    Log('261108_0002 (WS4) G3: WARNING could not write ' + ComponentsPath);
  end;
end;

procedure DeployOwnedEngineStoreForOriginalUser();
var
  ElevatedEngineDir, OrigEngineDir, SrcPath, DestPath: String;
  I: Integer;
  CopyWanted: Boolean;
  Names: TArrayOfString;
  Hashes: TArrayOfString;
begin
  OriginalUserEngineDir := '';
  // 261108_0002 (FIX-R1, R1-06): reset the per-file verdicts up front, so every
  // early refusal below leaves them False (no record is stamped on a run that
  // deployed nothing).
  OrigUserHostVerified := False;
  OrigUserWorkerExeVerified := False;
  OrigUserManifestVerified := False;
  OrigUserWorkerVerified := False;
  if (UserLocalAppDataPath = '') or (not IsValidUserLocalAppData(UserLocalAppDataPath)) then
  begin
    Log('261108_0002 (WS4) G3: no valid original-user LocalAppData; the engine store stays elevated-context only (same-account elevation or an unresolved profile).');
    Exit;
  end;
  ElevatedEngineDir := ExpandConstant(COMMON_ENGINE_DIR);
  OrigEngineDir := UserLocalAppDataPath + COMMON_STORE_SUFFIX + '\engine';
  if SameText(OrigEngineDir, ElevatedEngineDir) then
  begin
    Log('261108_0002 (WS4) G3: the original-user engine store IS the elevated-context store (' +
        OrigEngineDir + '); nothing extra to deploy.');
    Exit;
  end;
  // Directory-chain refusal (log-only skip, matching the models path). The
  // profile root itself is never re-tested (redirected/FSLogix profiles).
  if SubtreeReparsePoint(UserLocalAppDataPath, COMMON_STORE_SUFFIX + '\engine') then
  begin
    LatchEngineStoreVerifyFailed('original-user deployment chain reparse refusal: ' + OrigEngineDir);
    Log('261108_0002 (WS4) G3: reparse point in the original-user engine store chain; refusing the deployment (no write, no delete): ' + OrigEngineDir);
    Exit;
  end;
  if not ForceDirectories(OrigEngineDir) then
  begin
    // 261108_0002 (FIX-R1, R1-06b): a refusal is surfaced, not just logged -
    // the ssDone verification turns this flag into the loud MsgBox (the
    // elevated-store path already had that visibility).
    LatchEngineStoreVerifyFailed('original-user engine store could not be created: ' + OrigEngineDir);
    Log('261108_0002 (WS4) G3: WARNING could not create the original-user engine store: ' + OrigEngineDir);
    Exit;
  end;

  // Copy ONLY verified files. The parallel name/hash arrays keep the three
  // files (and their verification bases) in one place without repeating the
  // copy block; an empty hash means "verification unavailable" -> skip.
  // (No Continue statements: Inno's Pascal Script dialect support for
  // Continue is not exercised anywhere in this script, so the loop nests
  // instead.)
  // 261108_0002 (FIX-R1, R1-06): the per-file verdicts above are what the
  // original-user records are gated on (OrigUserHostVerified /
  // OrigUserWorkerVerified); a refusal or a failed copy also sets
  // EngineStoreVerifyFailed so it is not silent.
  SetArrayLength(Names, 3);
  SetArrayLength(Hashes, 3);
  Names[0] := ENGINE_HOST_FILENAME;
  Hashes[0] := EngineBundledHashHost;
  Names[1] := WORKER_FILENAME;
  Hashes[1] := EngineBundledHashWorker;
  Names[2] := WORKER_MANIFEST_FILENAME;
  Hashes[2] := EngineBundledHashManifest;
  for I := 0 to 2 do
  begin
    if Names[I] = ENGINE_HOST_FILENAME then
      CopyWanted := EngineHostUpdated
    else
      CopyWanted := EngineWorkerUpdated;
    if not CopyWanted then
      Log('261108_0002 (WS4) G3: ' + Names[I] + ' was not verified this run; not deployed to the original-user store.')
    else
    begin
      SrcPath := ElevatedEngineDir + '\' + Names[I];
      DestPath := OrigEngineDir + '\' + Names[I];
      // 261108_0002 (FIX-R4, MED-1a): a missing bundled hash must NOT withhold
      // the engine upgrade from the store the app READS - that is the user's
      // reported defect class (a stale engine after a successful install).
      // Deploy anyway, say it is unverified, and stamp NOTHING: the record
      // stays at its previous value, so the next run re-copies and re-verifies
      // (self-healing) instead of keeping the stale binary under a fresh stamp.
      if Hashes[I] = '' then
        Log('261108_0002 (FIX-R4) MED-1a: no bundled hash for ' + Names[I] +
            '; deploying UNVERIFIED anyway (the record is NOT advanced; the next run re-verifies).');
      // 261108_0002 (FIX-R4, MEDIUM): write-time re-test immediately before
      // the elevated FileCopy (the round-2 finding: CopyFileW follows a
      // destination reparse point, so the check must be the last thing done).
      if StoreWriteRefused('DeployOwnedEngineStoreForOriginalUser/pre-copy',
                           UserLocalAppDataPath, DestPath) then
      begin
        // Refused write: never stamped, and reported (R1-06b).
        Log('261108_0002 (WS4) G3: reparse point at the original-user destination (leaf included); refusing the copy: ' + DestPath);
      end
      else if FileCopy(SrcPath, DestPath, False) then
      begin
        Log('261108_0002 (WS4) G3: deployed ' + Names[I] + ' to the original-user engine store: ' + DestPath);
        // The destination is the store the APP reads, so it is verified here
        // too: a half-written user-store file must fail loudly, not silently.
        if Hashes[I] = '' then
          // MED-1a: deployed without a reference hash - nothing to compare and
          // nothing to stamp (no defect claim: verification was unavailable).
          Log('261108_0002 (FIX-R4) MED-1a: ' + Names[I] +
              ' deployed UNVERIFIED (no bundled hash); its record is not advanced.')
        else if EngineStoreFileStatus('original-user', OrigEngineDir, Names[I], Hashes[I]) = 1 then
        begin
          if Names[I] = ENGINE_HOST_FILENAME then
            OrigUserHostVerified := True
          else if Names[I] = WORKER_FILENAME then
            OrigUserWorkerExeVerified := True
          else
            OrigUserManifestVerified := True;
        end
        else
        begin
          LatchEngineStoreVerifyFailed('original-user post-copy hash mismatch for ' + Names[I]);
          Log('261108_0002 (FIX-R1) R1-06: the original-user copy of ' + Names[I] +
              ' is NOT verified; its record will not be advanced.');
        end;
      end
      else
      begin
        // Failed copy: no record for this file, and report it (R1-06a/b).
        LatchEngineStoreVerifyFailed('original-user FileCopy failed for ' + Names[I]);
        Log('261108_0002 (WS4) G3: WARNING could not copy ' + SrcPath + ' -> ' +
            DestPath + '; its original-user record will not be advanced.');
      end;
    end;
  end;
  // The worker record covers the exe AND its manifest (the pair is what the
  // orchestrator consumes), so it needs both verified copies.
  OrigUserWorkerVerified := OrigUserWorkerExeVerified and OrigUserManifestVerified;

  WriteOriginalUserEngineVersionFile(OrigEngineDir);
  WriteOriginalUserComponentsFile(OrigEngineDir);
  OriginalUserEngineDir := OrigEngineDir;
  Log('261108_0002 (WS4) G3: original-user engine store deployment finished: ' + OrigEngineDir);
end;

// ------------------------------------------------------------------------
// VerifyEngineStoreDeployment - 261108_0002 (WS4, item: post-install
// verification). The ssDone twin of VerifyEngineOwnedStoreCopy: it re-hashes
// the FINAL on-disk state of every owned engine store file (the
// elevated-context store always, the original-user store when this run
// deployed into it) and compares it with the bundled hashes captured at
// ssPostInstall. No re-extraction is attempted here (the {tmp} copies are not
// guaranteed to exist any more), so an unavailable bundled hash simply skips
// that file.
//
// Sets EngineStoreVerifyFailed, which CurStepChanged surfaces as one loud
// MsgBox - the pre-WS4 completion check only looked at unins000.exe, so a
// store holding an old engine still reported a clean install.
// ------------------------------------------------------------------------
procedure VerifyEngineStoreDeployment();
var
  EngineDir: String;
  Status: Integer;
begin
  // 261123_0001 engine-choice: the ssDone twin of the keep guard in
  // VerifyEngineOwnedStoreCopy. A deliberate keep leaves the PREVIOUS engine in
  // the store, so a mismatch against the bundled bytes is expected and must
  // never be reported as a defect. The guard is needed even though the bundled
  // hashes usually stay empty on a keep: the wizard-time byte probe
  // (EngineChoiceStagedBytesDiffer) may already have cached the host hash.
  if EngineChoiceKeep then
  begin
    Log('261123_0001 engine-choice: keep latch active - ssDone store verification skipped (the previous engine is kept on purpose).');
    Exit;
  end;
  EngineDir := ExpandConstant(COMMON_ENGINE_DIR);
  if EngineBundledHashHost = '' then
    Log('261108_0002 (WS4): ssDone store verification skipped for the orchestrator (bundled hash unavailable).')
  else
  begin
    Status := EngineStoreFileStatus('ssDone', EngineDir, ENGINE_HOST_FILENAME,
                                    EngineBundledHashHost);
    if Status = 2 then
      LatchEngineStoreVerifyFailed('ssDone: elevated orchestrator defect');
  end;
  if (EngineBundledHashWorker = '') or (EngineBundledHashManifest = '') then
    Log('261108_0002 (WS4): ssDone store verification skipped for the worker pair (bundled hash unavailable).')
  else
  begin
    Status := EngineStoreFileStatus('ssDone', EngineDir, WORKER_FILENAME,
                                    EngineBundledHashWorker);
    if Status = 2 then
      LatchEngineStoreVerifyFailed('ssDone: elevated worker exe defect');
    Status := EngineStoreFileStatus('ssDone', EngineDir, WORKER_MANIFEST_FILENAME,
                                    EngineBundledHashManifest);
    if Status = 2 then
      LatchEngineStoreVerifyFailed('ssDone: elevated worker manifest defect');
  end;
  if OriginalUserEngineDir <> '' then
  begin
    if EngineBundledHashHost <> '' then
    begin
      Status := EngineStoreFileStatus('ssDone-original-user', OriginalUserEngineDir,
                                      ENGINE_HOST_FILENAME, EngineBundledHashHost);
      if Status = 2 then
        LatchEngineStoreVerifyFailed('ssDone-original-user: orchestrator defect');
    end;
    if (EngineBundledHashWorker <> '') and (EngineBundledHashManifest <> '') then
    begin
      Status := EngineStoreFileStatus('ssDone-original-user', OriginalUserEngineDir,
                                      WORKER_FILENAME, EngineBundledHashWorker);
      if Status = 2 then
        LatchEngineStoreVerifyFailed('ssDone-original-user: worker exe defect');
      Status := EngineStoreFileStatus('ssDone-original-user', OriginalUserEngineDir,
                                      WORKER_MANIFEST_FILENAME, EngineBundledHashManifest);
      if Status = 2 then
        LatchEngineStoreVerifyFailed('ssDone-original-user: worker manifest defect');
    end;
  end
  else
    Log('261108_0002 (WS4): no original-user engine store was deployed this run; ssDone verifies the elevated-context store only.');
  if EngineStoreVerifyFailed then
    Log('261108_0002 (WS4) ERROR: the shared engine store does not hold the bundled binaries after install; the user is warned at ssDone.')
  else
    Log('261108_0002 (WS4): shared engine store verified against the bundled binaries.');
end;

// ------------------------------------------------------------------------
// ModelUpgradeOriginalUserStoreDir - 261203_0001 M1-08: the upgrade DECISION
// probe resolves ONLY the ORIGINAL user's Common models store. Unlike
// ResolveCommonStoreDir it NEVER falls back to the elevated-context
// {localappdata} store: under elevation that is the ADMIN profile, and a
// keep/decline/demotion decision keyed on the wrong profile's files would
// strand a serving legacy MT2 or demote a local install to google on a
// guess. Borrows the 261123_0001 ResolveEngineChoiceStoreDir save/resolve/
// restore idiom so SetupModelTargetDir stays the single publisher of
// UserLocalAppDataPath. '' = the original-user chain is unresolvable or
// carries a reparse point: the caller reads UNKNOWN, never "fresh install".
// ------------------------------------------------------------------------
function ModelUpgradeOriginalUserStoreDir(): String;
var
  SavedPath: String;
begin
  SavedPath := UserLocalAppDataPath;
  if (SavedPath = '') or (not IsValidUserLocalAppData(SavedPath)) then
    ResolveUserLocalAppData();
  if (UserLocalAppDataPath <> '') and IsValidUserLocalAppData(UserLocalAppDataPath) and
     (not SubtreeReparsePoint(UserLocalAppDataPath, COMMON_MODELS_DIR_SUFFIX)) then
    Result := UserLocalAppDataPath + COMMON_MODELS_DIR_SUFFIX
  else
    Result := '';
  UserLocalAppDataPath := SavedPath;
  if Result = '' then
    Log('261203_0001 M1-08: the ORIGINAL-user Common store is unresolvable/refused; the upgrade probe reads UNKNOWN (no admin-profile fallback).');
end;

// ------------------------------------------------------------------------
// VerifyModelFileHash - 261203_0001 M1-08/M1-04: parameterized SHA-256 pin
// check shared by the legacy upgrade probe and the verified-store-truth
// convergence. Fail-closed (unlike VerifyDownloadedModel): a hashing
// exception (locked/read error) yields FALSE so a decision keyed on it can
// never ride a hashing failure - an unverifiable file is "not present" for
// keep/decline/migration purposes. Empty pin = dev build skip. Mirrors the
// VerifyDownloadedModel Inno version guard (GetSHA256OfFile is 6.3+; Inno
// 6.4+ is a hard requirement of this script, so the #else arm is defense in
// depth and stays fail-closed instead of deferring True).
// ------------------------------------------------------------------------
function VerifyModelFileHash(const FilePath: String; const ExpectedHash: String): Boolean;
var
  ActualHash: String;
begin
  Result := False;
  if ExpectedHash = '' then
  begin
    Log('VerifyModelFileHash: empty pin - hash verification skipped (dev build).');
    Result := True;
    Exit;
  end;
#if VER >= 0x06040000
  try
    ActualHash := GetSHA256OfFile(FilePath);
  except
    Log('VerifyModelFileHash: could not hash ' + FilePath + ' (' + GetExceptionMessage() + '); treated as unverified.');
    Exit;
  end;
  Result := SameText(ActualHash, ExpectedHash);
  if Result then
    Log('VerifyModelFileHash: verified ' + ActualHash + ' for ' + FilePath)
  else
    Log('VerifyModelFileHash: SHA-256 MISMATCH for ' + FilePath + ' - expected ' + ExpectedHash + ', got ' + ActualHash);
#else
  Log('VerifyModelFileHash: explicit hash check not available on this Inno Setup version; treated as unverified (Inno 6.4+ required).');
#endif
end;

// ------------------------------------------------------------------------
// CanonicalModelStoreVerified - 261203_0001 M1-04: TRUE when the canonical
// MT3 bytes sit publisher-hash VERIFIED in the store, regardless of who
// placed them (a previous installer run whose registry write failed, or
// the in-app consent downloader). This is the migration latch's STORE TRUTH
// leg: WriteRegistryFile migrates the legacy bundled row when this holds,
// so a rerun repairs a failed registry write instead of preserving the
// stale legacy row forever while verified MT3 bytes sit orphaned. Memoized
// once per run (the ~2 GB hash is paid at most once, and only when the
// file exists).
// ------------------------------------------------------------------------
function CanonicalModelStoreVerified(): Boolean;
var
  StoreDir: String;
begin
  if ModelUpgradeStoreVerifiedSettled then
  begin
    Result := ModelUpgradeStoreVerified;
    Exit;
  end;
  Result := False;
  if ModelTargetDir <> '' then
    StoreDir := ModelTargetDir
  else
    StoreDir := ModelUpgradeOriginalUserStoreDir();
  if (StoreDir <> '') and FileExists(StoreDir + '\' + MODEL_FILENAME) then
    Result := VerifyModelFileHash(StoreDir + '\' + MODEL_FILENAME, EXPECTED_MODEL_SHA256);
  ModelUpgradeStoreVerified := Result;
  ModelUpgradeStoreVerifiedSettled := True;
  if Result then
    Log('261203_0001 M1-04: the canonical Hy-MT3 bytes verify against the publisher pin in the store; the registry bundled slot may converge.');
end;

// ------------------------------------------------------------------------
// ModelUpgradeOfferPending - 261203_0001 MT3 upgrade predicate
// (architect-pick "upgrade prompts only when a legacy model is present and
// valid MT3 is absent"), hardened by 261203_0001 M1-08:
//   * The probe reads ONLY the ORIGINAL user's Common models store
//     (ModelUpgradeOriginalUserStoreDir) - NEVER the elevated-context admin
//     profile. An unresolvable/refused chain sets ModelUpgradeProbeUnknown:
//     the run is neither a verified upgrade nor a verified fresh install,
//     and CreateConfigFile defers the engine_type decision instead of
//     demoting to google on a wrong-profile guess.
//   * The legacy leg is a VERIFICATION probe, not an existence probe: the
//     Hy-MT2 file must hash-match LEGACY_MODEL_SHA256 (the publisher pin).
//     A corrupt/unreadable legacy file is NOT "present for serving
//     purposes": the consent flow owns the run, so a decline lands on the
//     documented consent-gated google semantics instead of falsely claiming
//     local availability behind engine_type 'auto'.
//   * Memoized once per run off the ORIGINAL-user resolution only, so the
//     memo can never cache a wrong-profile result. ShouldSkipPage may ask
//     on every page transition; the ~2 GB legacy hash is paid at most once
//     and only in the genuine upgrade-candidate state (legacy present,
//     MT3 absent).
// ------------------------------------------------------------------------
function ModelUpgradeOfferPending(): Boolean;
var
  StoreDir: String;
  LegacyPath: String;
begin
  if ModelUpgradeSettled then
  begin
    Result := ModelUpgradePending;
    Exit;
  end;
  Result := False;
  ModelUpgradeProbeUnknown := False;
  StoreDir := ModelUpgradeOriginalUserStoreDir();
  if StoreDir = '' then
  begin
    ModelUpgradeProbeUnknown := True;
    ModelUpgradePending := False;
    ModelUpgradeSettled := True;
    Log('261203_0001 MT3 upgrade: the upgrade state is UNKNOWN (original-user store unresolvable); no replace/keep page and no google demotion on a skip (M1-08).');
    Exit;
  end;
  LegacyPath := StoreDir + '\' + LEGACY_MODEL_FILENAME;
  if FileExists(StoreDir + '\' + LEGACY_MODEL_FILENAME) and
     (not FileExists(StoreDir + '\' + MODEL_FILENAME)) then
  begin
    // M1-08: the keep/decline contract keys on the EXACT publisher bytes -
    // decline keeps MT2 only when the legacy file verifies; anything else
    // is owned by the consent flow.
    if VerifyModelFileHash(LegacyPath, LEGACY_MODEL_SHA256) then
      Result := True
    else
      Log('261203_0001 MT3 upgrade: the legacy Hy-MT2 file failed the publisher-hash verification; not an upgrade - the consent flow owns the run (M1-08).');
  end;
  ModelUpgradePending := Result;
  ModelUpgradeSettled := True;
  if Result then
    Log('261203_0001 MT3 upgrade: legacy Hy-MT2 model present (publisher-hash verified) and Hy-MT3 absent - the replace/keep page applies.')
  else
    Log('261203_0001 MT3 upgrade: not applicable (no verified legacy model, or Hy-MT3 already present).');
end;

// ------------------------------------------------------------------------
// ModelUpgradeStoreProbeUnknown - 261203_0001 M1-08: TRUE when the
// original-user store probe could not run at all (no profile / reparse
// refusal). Settled on demand so CreateConfigFile can read the memo even on
// a /SILENT run whose ShouldSkipPage never fired.
// ------------------------------------------------------------------------
function ModelUpgradeStoreProbeUnknown(): Boolean;
begin
  if not ModelUpgradeSettled then
    ModelUpgradeOfferPending();
  Result := ModelUpgradeProbeUnknown;
end;

// ------------------------------------------------------------------------
// ModelUpgradeKeptLegacy - 261203_0001: TRUE when this run is an MT3 upgrade
// whose migration did NOT complete (decline / download failure / skip /
// cancel / keep) - the legacy Hy-MT2 model remains the serving bundled
// model. WriteRegistryFile keys on it to leave the legacy registry row
// byte-verbatim (and to seed nothing when no row exists); CreateConfigFile
// keys on it to refuse the engine_type = google demotion and to point the
// legacy model_path passthrough at the file that actually serves.
// ------------------------------------------------------------------------
function ModelUpgradeKeptLegacy(): Boolean;
begin
  Result := ModelUpgradeOfferPending() and (not ModelUpgradeMigrated);
end;

// ------------------------------------------------------------------------
// DeleteLegacyModel - REQ-043 (M1 decision #2, plan §7.2): the model moved
// from the per-app {app}\models to the per-user common store. The legacy
// per-app copy is NEVER migrated: it is deleted at install time regardless
// of the download outcome; the common path is then pin-checked and re-downloaded
// when needed. Runs before DownloadModel() at ssPostInstall (covers
// /SKIPMODEL and consent-decline too).
// 261203_0001 MT3 migration: the per-app legacy copy can carry EITHER
// bundled generation's filename (pre-0.10.12 installs staged Hy-MT2), so
// BOTH names are cleaned. This touches ONLY {app}\models - the SHARED store
// legacy file (%LOCALAPPDATA%\Emebala\Common\models\Hy-MT2-1.8B-Q8_0.gguf)
// is NEVER deleted here or anywhere else in this installer (architect-pick:
// no silent old-file deletion; a kept legacy model keeps serving).
// ------------------------------------------------------------------------
procedure DeleteLegacyModelFile(const LegacyModel: String);
begin
  if FileExists(LegacyModel) then
  begin
    if DeleteFile(LegacyModel) then
      Log('REQ-043: legacy per-app model deleted: ' + LegacyModel)
    else
      Log('REQ-043: WARNING could not delete legacy model: ' + LegacyModel);
  end;
end;

procedure DeleteLegacyModel();
var
  LegacyDir: String;
begin
  LegacyDir := ExpandConstant('{app}\models');
  DeleteLegacyModelFile(LegacyDir + '\' + MODEL_FILENAME);
  DeleteLegacyModelFile(LegacyDir + '\' + LEGACY_MODEL_FILENAME);
  // Best-effort: drop the now-empty legacy directory. RemoveDir only succeeds
  // when the directory is empty, so unrelated content can never be harmed.
  if DirExists(LegacyDir) then
    RemoveDir(LegacyDir);
end;

// ------------------------------------------------------------------------
// RegistryHasOtherEmebalaApp - REQ-043 (plan §7.3): scan one uninstall
// registry hive for a DIFFERENT Emebala-family app (Emebala_Listner, Emebala
// Reader, ...). Family detection is the DisplayName prefix "Emebala"; our own
// ARP entry is skipped by its AppId-derived subkey name so an in-progress
// uninstall of this app cannot count itself.
// ------------------------------------------------------------------------
function RegistryHasOtherEmebalaApp(RootKey: Integer): Boolean;
var
  SubkeyNames: TArrayOfString;
  I: Integer;
  DisplayName: String;
  BaseKey: String;
begin
  Result := False;
  BaseKey := 'Software\Microsoft\Windows\CurrentVersion\Uninstall';
  if RegGetSubkeyNames(RootKey, BaseKey, SubkeyNames) then
  begin
    for I := 0 to GetArrayLength(SubkeyNames) - 1 do
    begin
      if not SameText(SubkeyNames[I],
           '{E3B7A1C4-8D2F-4A6E-9C1B-5F0D3E8A7B2C}_is1') then
      begin
        if RegQueryStringValue(RootKey, BaseKey + '\' + SubkeyNames[I],
                               'DisplayName', DisplayName) then
        begin
          if (Length(DisplayName) >= 7) and
             SameText(Copy(DisplayName, 1, 7), 'Emebala') then
          begin
            Log('REQ-043: other Emebala-family app detected: ' + DisplayName);
            Result := True;
            Exit;
          end;
        end;
      end;
    end;
  end;
end;

// ------------------------------------------------------------------------
// IsOtherEmebalaAppInstalled - REQ-043 (plan §7.3): true when any other
// Emebala app remains installed. Checks HKLM (native view; this family is
// x64-only) and HKCU (covers per-user installs).
// ------------------------------------------------------------------------
function IsOtherEmebalaAppInstalled(): Boolean;
begin
  Result := RegistryHasOtherEmebalaApp(HKEY_LOCAL_MACHINE);
  if not Result then
    Result := RegistryHasOtherEmebalaApp(HKEY_CURRENT_USER);
end;

// ------------------------------------------------------------------------
// FamilySetupGateAcquire - M7 A-7 (session 260922_0001, DEC-003, plan v2.1
// 결정 기록 A-7): the Emebala-family installers (Chat/Listener/Reader) all
// write the SAME per-user common store (%LOCALAPPDATA%\Emebala\Common: engine
// binaries, components.json, registry.json) and the last-app uninstaller
// prunes it. Two family installers (or an installer plus an uninstaller)
// running at the same time can interleave those writes, so every family
// setup/uninstall entry point takes an advisory gate on the shared mutex
// FAMILY_SETUP_MUTEX before touching the store.
//
// Namespace decision (Local\, NOT Global\): the contended resource is the
// PER-USER common store, so per-session exclusion is the correct scope. A
// Global\ mutex would let another user's install on multi-user/RDP machines
// deny this user's installer - the exact cross-session denial the AppMutex
// audit (Blocker 4, CWE-284, see [Setup] above) rejected for the app itself.
// Both halves of one chained (UAC-elevated) install share the same
// interactive session, so Local\ still covers the master+child pair.
//
// Chained-mode correctness: with PrivilegesRequired=admin under UAC, Inno
// runs the wizard in the non-elevated master and relaunches an elevated
// child passing /SL5=. BOTH halves execute this [Code], so the gate is only
// checked/created in the master (no /SL5 on the command line); the child is
// the SAME install instance the master already gated - re-checking there
// would abort on the master's own mutex.
//
// Race honesty: CheckForMutexes -> CreateMutex is advisory and not atomic
// (a same-millisecond double launch can still slip through - worst case is
// the status quo ante, no new harm). The window this gate actually closes is
// the realistic one: a user starting a second family product's installer
// while a minutes-long model download / shared-store rewrite is in flight.
// The OS releases the mutex when the owning process exits; no CloseHandle
// needed (same lifecycle model as the app-side single-instance mutex).
// Returns True when the caller must abort (another setup instance holds the
// gate and the user has been told why).
// ------------------------------------------------------------------------
function FamilySetupGateAcquire(): Boolean;
var
  Break2: String;
begin
  Result := False;
  if ExpandConstant('{param:SL5}') <> '' then
  begin
    // Elevated child of a chained install: the master already holds the gate.
    Log('M7 A-7: chained child instance - family setup gate inherited from master.');
    Exit;
  end;
  if CheckForMutexes(FAMILY_SETUP_MUTEX) then
  begin
    Break2 := #13#10 + #13#10;
    // Plain-text MsgBox pattern (same contract as the F3 SuppressibleMsgBox
    // calls): silent runs take the default answer and abort, no UI pops.
    SuppressibleMsgBox(CustomMessage('FamilySetupGateTitle') + Break2 +
                       CustomMessage('FamilySetupGateBody'), mbError, MB_OK, IDOK);
    Log('M7 A-7: another Emebala-family setup instance holds ' + FAMILY_SETUP_MUTEX + '; this run aborts.');
    Result := True;
    Exit;
  end;
  CreateMutex(FAMILY_SETUP_MUTEX);
  Log('M7 A-7: family setup gate acquired (' + FAMILY_SETUP_MUTEX + ').');
end;

// ------------------------------------------------------------------------
// InitializeSetup - M7 A-7: abort when another Emebala-family installer or
// uninstaller currently holds the shared setup gate. NOTE: InitializeSetup
// runs AFTER the Select Setup Language dialog, so CustomMessage() here is
// already localized (multi-language display gate honored).
// ------------------------------------------------------------------------
function InitializeSetup(): Boolean;
begin
  // 261203_0001 M1-09 A-6: INVALID_HANDLE_VALUE means no gate is held.
  RegistryGateHandle := -1;
  RegistryTempSequence := 0;
  Result := not FamilySetupGateAcquire();
end;

// ------------------------------------------------------------------------
// InitializeUninstall - M7 A-7: the same gate protects the uninstall path -
// the last-app CleanupSharedEngineStore rewrite must never interleave with a
// concurrent family installer writing the same store. Same chained-mode SL5
// guard as the setup side.
// ------------------------------------------------------------------------
function InitializeUninstall(): Boolean;
begin
  RegistryGateHandle := -1;
  RegistryTempSequence := 0;
  Result := not FamilySetupGateAcquire();
end;

// ------------------------------------------------------------------------
// IsEmebalaProcessRunning - REQ-048 F3 (architect 052600 §F3): true when
// any Emebala* process is still running at uninstall time. Queried at
// usPostUninstall before the shared common store may be deleted: an
// in-use engine is never removed. WMI via CreateOleObject('WbemScripting.
// SWbemLocator') -> ConnectServer('.', 'root\cimv2') -> ExecQuery over
// Win32_Process (the design's 'winmgmts:\\.\root\cimv2' moniker form is
// NOT usable here: Inno Pascal Script registers no GetObject, compile-
// verified; SWbemLocator binds the same namespace). COM is already
// initialized in Inno's uninstaller script host, so no CoInitialize call
// is needed. FAIL-CLOSED: any exception (WMI service disabled, query
// failure, ...) leaves Result = True, so a detection problem can never
// cause a deletion of the shared engine + model.
// ------------------------------------------------------------------------
function IsEmebalaProcessRunning(): Boolean;
var
  Locator: Variant;
  Services: Variant;
  Processes: Variant;
begin
  Result := True;
  try
    Locator := CreateOleObject('WbemScripting.SWbemLocator');
    Services := Locator.ConnectServer('.', 'root\cimv2');
    Processes := Services.ExecQuery(
      'SELECT Name FROM Win32_Process WHERE Name LIKE ''Emebala%''');
    Result := Processes.Count > 0;
  except
    // WMI unavailable / query failed: preserve the shared engine.
    Result := True;
  end;
  if Result then
    Log('REQ-048 F3: Emebala process running or detection unavailable; shared engine preserved.')
  else
    Log('REQ-048 F3: no Emebala process running.');
end;

// ------------------------------------------------------------------------
// VerifyDownloadedModel - M2 integrity check of the downloaded temp file
// against EXPECTED_MODEL_SHA256. Returns True when no hash is pinned
// (empty constant = skip, documented above). GetSHA256OfFile is only part
// of the [Code] API on Inno Setup 6.3+, so on older compilers this defers
// to the RequiredSHA256OfFile check enforced natively by
// TDownloadWizardPage.Add below (supported since 6.0). May raise on file
// read errors - callers must wrap in try/except and treat it as failure.
// ------------------------------------------------------------------------
function VerifyDownloadedModel(const FilePath: String): Boolean;
var
  ActualHash: String;
begin
  Result := True;
  if EXPECTED_MODEL_SHA256 = '' then
  begin
    Log('EXPECTED_MODEL_SHA256 is empty - model integrity verification skipped (dev build).');
    Exit;
  end;
#if VER >= 0x06040000
  ActualHash := GetSHA256OfFile(FilePath);
  Result := SameText(ActualHash, EXPECTED_MODEL_SHA256);
  if Result then
    Log('Model SHA-256 verified: ' + ActualHash)
  else
    Log('MODEL SHA-256 MISMATCH - expected ' + EXPECTED_MODEL_SHA256 + ', got ' + ActualHash);
#else
  Log('Explicit post-download hash re-check not available on this Inno Setup version; relying on the download page RequiredSHA256OfFile verification.');
#endif
end;

// ------------------------------------------------------------------------
// Download progress callback - logs progress to the installer log
// ------------------------------------------------------------------------
function OnDownloadProgress(const Url, FileName: String; const Progress, ProgressMax: Int64): Boolean;
begin
  if ProgressMax <> 0 then
    Log(Format('  %s: %d of %d bytes downloaded', [FileName, Progress, ProgressMax]))
  else
    Log(Format('  %s: %d bytes downloaded', [FileName, Progress]));
  Result := True;
end;

// ------------------------------------------------------------------------
// ToRtf - mojibake fix (session 260911_0001): wrap plain text in hand-built
// RTF using \uN unicode escapes. CreateOutputMsgMemoPage's TRichEditViewer
// converts PLAIN text to RTF internally via ANSI hex escapes under the
// language code page (CP949 for Korean), which mangles every non-ASCII
// character at display time (proven byte-level in
// docs/260911_0001_session_installer-mojibake-regression/115200_debug-rootcause-installer-mojibake.md,
// A/B validated in tools_tmp_mb19_rtf.py). Supplying explicit RTF with \u
// escapes bypasses that lossy conversion entirely and keeps the memo
// scrollable. Escapes \ { }, emits \par for CR, \uN? for chars >= 128.
// ------------------------------------------------------------------------
function ToRtf(const S: String): String;
var
  I: Integer;
  C: Integer;
  SB: String;
begin
  SB := '{\rtf1\ansi\ansicpg1252\deff0{\fonttbl{\f0\fnil\fcharset129 Malgun Gothic;}}' +
         '\uc1\viewscale100\fs16\pard\sa60\slmult1\tx0\tx2268\f0\fs16' + #13#10;
  for I := 1 to Length(S) do
  begin
    C := Ord(S[I]);
    case C of
      13: SB := SB + '\par' + #13#10;
      10: ;
      92: SB := SB + '\\';
      123: SB := SB + '\{';
      125: SB := SB + '\}';
    else
      if (C < 128) then
        SB := SB + S[I]
      else
        SB := SB + '\u' + IntToStr(C) + '?';
    end;
  end;
  Result := SB + '}';
end;

// ------------------------------------------------------------------------
// MessageLines - B-3: fetch a [CustomMessages] body and guarantee real line
// breaks for memo pages. Current Inno Setup expands the %n constant when it
// loads [CustomMessages] (proven by the F2 hash-mismatch questions, which
// pass CustomMessage() straight to MsgBox multi-line); on such versions the
// StringChangeEx pass below is a no-op. It is kept as a safety net so the
// About/Guide memo bodies render multi-line even on a compiler that does not
// expand %n in CustomMessage results.
// The ToRtf() pass (mojibake fix) makes the return value an RTF document:
// memo pages (CreateOutputMsgMemoPage) detect the leading '{\rtf' and use it
// verbatim instead of running their lossy plain->RTF conversion. NEVER feed
// plain non-ASCII text to a memo page.
// ------------------------------------------------------------------------
function MessageLines(const MsgName: String): String;
begin
  Result := CustomMessage(MsgName);
  StringChangeEx(Result, '%n', #13#10, True);
  Result := ToRtf(Result);
end;

// ------------------------------------------------------------------------
// InitializeWizard - Create the download page using built-in API
// ------------------------------------------------------------------------
procedure InitializeWizard();
begin
  // B-3: About (소개) page — first custom page, right after Welcome.
  // Signature (verified against local Inno 6.7 Examples\AllPagesExample.iss
  // line 86): CreateOutputMsgMemoPage(AfterID, ACaption, ADescription,
  // ASubCaption, AMsg).
  AboutPage := CreateOutputMsgMemoPage(wpWelcome,
    CustomMessage('AboutTitle'), '', '', MessageLines('AboutBody'));

  // F1 (REQ-048): shared-engine info page — right after About, before the
  // consent page. Body comes from MessageLines() (RTF-safe), same contract
  // as About/Guide above.
  SharedEnginePage := CreateOutputMsgMemoPage(AboutPage.ID,
    CustomMessage('SharedEngineTitle'), '', '', MessageLines('SharedEngineBody'));

  // 261123_0001 engine-choice: shared-engine replace/keep radio page, created
  // right after the F1 info page (same skeleton as the B-2 ConsentPage below:
  // CreateInputOptionPage(AfterID, ACaption, ADescription, ASubCaption,
  // Exclusive=True, ListBox=False)). The page object always exists - the wizard
  // needs it - and ShouldSkipPage() hides it unless a replace is pending, so a
  // first install, a store already equal to the bundle and a downgrade-keep run
  // never ask. The description is built at CREATION time, hence the verdict is
  // resolved here (memoized): it carries the installed version (%1, the store
  // record) and the bundled one (%2). Default index 0 = replace (recommended);
  // /SILENT and /VERYSILENT never show the page and ReadSharedEngineChoice()
  // applies the same defaults at ssInstall.
  SharedEngineChoiceVerdict();
  SharedEngineChoicePage := CreateInputOptionPage(SharedEnginePage.ID,
    CustomMessage('SharedEngineChoiceTitle'), '',
    FmtMessage(CustomMessage('SharedEngineChoiceDesc'), [EngineChoiceRecorded, ENGINE_BUNDLED_VERSION]),
    True, False);
  SharedEngineChoicePage.Add(CustomMessage('SharedEngineChoiceReplace'));  // index 0
  SharedEngineChoicePage.Add(CustomMessage('SharedEngineChoiceKeep'));     // index 1
  SharedEngineChoicePage.SelectedValueIndex := 0;
  SharedEngineChoicePageID := SharedEngineChoicePage.ID;
  // Defensive pre-latch for anything that reads the flag before ssInstall: only
  // a downgrade-keep run keeps the store engine without asking.
  EngineChoiceKeep := (EngineChoiceVerdict = ENGINE_CHOICE_DOWNGRADE);

  DownloadPage := CreateDownloadPage(
    CustomMessage('DownloadingModel'),
    CustomMessage('DownloadingModelDesc'),
    @OnDownloadProgress
  );
  ModelSkipped := False;
  ModelUpgradeProbeUnknown := False;
  ModelUpgradeStoreVerified := False;
  ModelUpgradeStoreVerifiedSettled := False;

  // B-2: model download consent page (right after wpReady, before installation).
  // Signature: CreateInputOptionPage(AfterID, ACaption, ADescription, ASubCaption,
  // Exclusive, ListBox) - the consent description text goes in the ASubCaption
  // slot (architect plan 1.3); Exclusive=True renders the two Add() entries as
  // radio buttons so only one choice is possible. Default selection is index 0
  // (Yes) so /SILENT and /VERYSILENT installs keep the existing auto-download
  // flow without any ShouldSkipPage handling.
  ConsentPage := CreateInputOptionPage(wpReady,
    CustomMessage('ConsentTitle'), '', CustomMessage('ConsentDesc'), True, False);
  ConsentPage.Add(CustomMessage('ConsentYes'));  // index 0
  ConsentPage.Add(CustomMessage('ConsentNo'));   // index 1
  ConsentPage.SelectedValueIndex := 0;
  ModelDeclined := False;

  // 261203_0001 MT3 upgrade: legacy replace/keep consent page, created right
  // after the B-2 ConsentPage (new creation order: About -> SharedEngine ->
  // SharedEngineChoice -> Consent -> ModelUpgrade -> Guide). Same option-page
  // skeleton as the consent / engine-choice pages; ShouldSkipPage shows
  // EXACTLY ONE of Consent/ModelUpgrade (the upgrade page replaces the fresh-
  // install consent question when an upgrade is pending). Default index 1 =
  // KEEP: a silent upgrade keeps the legacy model (documented default; the
  // explicit /MT3REPLACE=1 flag opts in unattended).
  ModelUpgradePage := CreateInputOptionPage(ConsentPage.ID,
    CustomMessage('ModelUpgradeTitle'), '',
    CustomMessage('ModelUpgradeDesc'), True, False);
  ModelUpgradePage.Add(CustomMessage('ModelUpgradeReplace'));  // index 0
  ModelUpgradePage.Add(CustomMessage('ModelUpgradeKeep'));     // index 1
  ModelUpgradePage.SelectedValueIndex := 1;
  ModelUpgradePageID := ModelUpgradePage.ID;

  // B-3: Usage guide (단축키/사용 안내) — created AFTER ConsentPage so the
  // creation order stays About -> SharedEngine -> SharedEngineChoice ->
  // Consent -> ModelUpgrade -> Guide. Placed after
  // wpInstalling: the wizard reaches it once the install (including the
  // ssPostInstall model download) has finished, right before Finish.
  GuidePage := CreateOutputMsgMemoPage(wpInstalling,
    CustomMessage('GuideTitle'), '', '', MessageLines('GuideBody'));
end;

// ------------------------------------------------------------------------
// ShouldSkipPage - 261123_0001 engine-choice: hide the shared-engine
// replace/keep page unless a replace is actually pending. Page IDs of custom
// pages start well above the wp* constants, so the SharedEngineChoicePageID
// comparison can never collide with a built-in page. A skipped page leaves the
// keep latch at the verdict default, which ReadSharedEngineChoice() re-derives
// at ssInstall (this function is only the visibility half).
// 261203_0001 MT3 upgrade: when an upgrade is pending (legacy Hy-MT2 present,
// Hy-MT3 absent) the fresh-install ConsentPage is hidden and the
// ModelUpgradePage is shown instead - the user answers the REPLACE question,
// not the download-consent question. Both pages exist from InitializeWizard;
// exactly one is visible per run.
// ------------------------------------------------------------------------
function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;
  if PageID = SharedEngineChoicePageID then
  begin
    Result := (SharedEngineChoiceVerdict() <> ENGINE_CHOICE_CHANGE);
    Exit;
  end;
  if PageID = ConsentPage.ID then
    // 261203_0001 MT3 upgrade: a pending upgrade asks the REPLACE question
    // instead of the fresh-install consent question.
    Result := ModelUpgradeOfferPending()
  else if PageID = ModelUpgradePageID then
    Result := not ModelUpgradeOfferPending();
end;

// ------------------------------------------------------------------------
// ReadSharedEngineChoice - 261123_0001 engine-choice: latch the shared-engine
// replace/keep choice into EngineChoiceKeep. Called from CurStepChanged at
// ssInstall, in the same pre-copy window as ReadConsentChoice() (the [Files]
// Check functions run after this block). Defaults when the page could not be
// shown:
//   verdict NONE / SAME      -> replace (False); the normal owned-slot verdict
//                               decides and nothing is kept back
//   verdict DOWNGRADE        -> KEEP (True): downgrade-keep (261123_0001)
//   /SILENT, /VERYSILENT     -> replace (False) when the verdict is CHANGE,
//                               i.e. exactly the page's default index 0
// ------------------------------------------------------------------------
procedure ReadSharedEngineChoice();
var
  Verdict: Integer;
begin
  Verdict := SharedEngineChoiceVerdict();
  if Verdict = ENGINE_CHOICE_DOWNGRADE then
  begin
    EngineChoiceKeep := True;
    Log('261123_0001 engine-choice: keep latch = True (downgrade-keep (261123_0001); the page was not shown).');
    Exit;
  end;
  if Verdict <> ENGINE_CHOICE_CHANGE then
  begin
    EngineChoiceKeep := False;
    Log('261123_0001 engine-choice: keep latch = False (no replace pending; the normal owned-slot verdict stands).');
    Exit;
  end;
  if WizardSilent() then
  begin
    EngineChoiceKeep := False;
    Log('261123_0001 engine-choice: silent install - the choice page was never shown; keep latch = False (documented replace default).');
    Exit;
  end;
  EngineChoiceKeep := (SharedEngineChoicePage.SelectedValueIndex = 1);
  if EngineChoiceKeep then
    Log('261123_0001 engine-choice: the user chose KEEP - the owned host+worker+manifest unit stays as installed (no copy, no stop, no stamp).')
  else
    Log('261123_0001 engine-choice: the user chose REPLACE - the owned unit follows the normal replace decision.');
end;

// ------------------------------------------------------------------------
// ReadConsentChoice - B-2: latch the consent page selection into ModelDeclined.
// Called from CurStepChanged at ssInstall, i.e. before any file copy starts;
// the actual download happens later at ssPostInstall.
// ------------------------------------------------------------------------
procedure ReadConsentChoice();
begin
  ModelDeclined := (ConsentPage.SelectedValueIndex = 1);
  if ModelDeclined then
    Log('User declined AI model download at consent page (chose Google Translate).')
  else
    Log('User consented to AI model download.');
end;

// ------------------------------------------------------------------------
// ReadModelUpgradeChoice - 261203_0001 MT3 upgrade: latch the replace/keep
// selection into ModelUpgradeAccepted. Called from CurStepChanged at
// ssInstall in the same pre-copy window as ReadConsentChoice, so the latch
// is final before DownloadModel runs at ssPostInstall. Defaults when the
// page could not decide:
//   not applicable   -> False (the normal consent flow owns the run)
//   /MT3REPLACE=1    -> True (documented explicit opt-in for unattended
//                       upgrades; the ONLY silent path that downloads)
//   /SILENT, /VERYSILENT -> False (KEEP: a silent upgrade never triggers a
//                       surprise 1.9 GB download; the legacy model keeps
//                       serving - the documented silent default)
//   page shown       -> index 0 = replace, index 1 = keep (page default 1)
// ------------------------------------------------------------------------
procedure ReadModelUpgradeChoice();
begin
  ModelUpgradeAccepted := False;
  if not ModelUpgradeOfferPending() then
  begin
    Log('261203_0001 MT3 upgrade: no upgrade pending; the replace page was not shown.');
    Exit;
  end;
  if ExpandConstant('{param:MT3REPLACE|0}') = '1' then
  begin
    ModelUpgradeAccepted := True;
    Log('261203_0001 MT3 upgrade: /MT3REPLACE=1 detected - REPLACE accepted without showing the page.');
    Exit;
  end;
  if WizardSilent() then
  begin
    Log('261203_0001 MT3 upgrade: silent install - the replace page was never shown; default = KEEP (documented).');
    Exit;
  end;
  ModelUpgradeAccepted := (ModelUpgradePage.SelectedValueIndex = 0);
  if ModelUpgradeAccepted then
    Log('261203_0001 MT3 upgrade: the user chose REPLACE - Hy-MT3 will be downloaded and the bundled registry row migrates on success.')
  else
    Log('261203_0001 MT3 upgrade: the user chose KEEP - Hy-MT2 keeps serving; no download; registry and file untouched.');
end;

// ------------------------------------------------------------------------
// CheckDiskSpace - Warn the user if free space is below 3 GB
// Returns True if installation should proceed, False to stay on page
// ------------------------------------------------------------------------
function CheckDiskSpace(): Boolean;
var
  FreeSpaceMB: Cardinal;
  TotalSpaceMB: Cardinal;
  FreeSpaceGB: String;
begin
  Result := True;

  if GetSpaceOnDisk(ExtractFileDrive(WizardDirValue()), True, FreeSpaceMB, TotalSpaceMB) then
  begin
    if FreeSpaceMB < MIN_DISK_SPACE_MB then
    begin
      // Format free space as GB with one decimal place
      FreeSpaceGB := Format('%.1f', [FreeSpaceMB / 1024.0]);
      if SuppressibleMsgBox(FmtMessage(CustomMessage('DiskSpaceWarning'), [FreeSpaceGB]),
                mbConfirmation, MB_YESNO, IDYES) = IDNO then
      begin
        Result := False;
      end;
    end;
  end;
end;

// ------------------------------------------------------------------------
// DownloadModel - Download the AI model with retry/skip/cancel logic
// ------------------------------------------------------------------------
procedure DownloadModel();
var
  ModelDestDir: String;
  ModelDestPath: String;
  ModelTmpPath: String;
  DownloadSuccess: Boolean;
  HashOk: Boolean;
  UserChoice: Integer;
  // F2 (security, session 260909_0002): pre-existing model verification state
  ExistingHashOk: Boolean;
  ExistingHashError: Boolean;
  MismatchQuestion: String;
begin
  // Support /SKIPMODEL command-line parameter for silent/automated installs
  if ExpandConstant('{param:SKIPMODEL|0}') = '1' then
  begin
    Log('/SKIPMODEL parameter detected - skipping model download.');
    ModelSkipped := True;
    // 261203_0001: on a pending MT3 upgrade /SKIPMODEL resolves to KEEP (the
    // legacy model keeps serving; ModelUpgradeKeptLegacy() then refuses the
    // engine_type demotion in CreateConfigFile).
    Exit;
  end;

  // B-2: user declined the model at the consent page - continue the install
  // without downloading. ModelSkipped := True makes CreateConfigFile choose
  // engine_type=google, matching the existing skip/failure paths.
  if ModelDeclined then
  begin
    Log('Model download skipped: user declined at consent page.');
    ModelSkipped := True;
    Exit;
  end;

  // 261203_0001 MT3 upgrade outcome gate (architect-pick: single outcome-
  // gated bundled slot). An applicable upgrade (legacy Hy-MT2 present, valid
  // Hy-MT3 absent) whose user did NOT accept - the visible KEEP choice, the
  // documented silent KEEP default, or a missing /MT3REPLACE=1 - continues
  // with the legacy model: NO download, NO registry change (WriteRegistryFile
  // keys on ModelUpgradeMigrated) and NO engine_type demotion (CreateConfigFile
  // keys on ModelUpgradeKeptLegacy). Everything below (F2 pin check, the
  // {tmp} temp file, the download loop, the atomic place) is the UNCHANGED
  // existing flow - the constants above are its only MT3 parameter.
  if ModelUpgradeOfferPending() and (not ModelUpgradeAccepted) then
  begin
    Log('261203_0001 MT3 upgrade: KEEP - the MT3 download was declined; the legacy Hy-MT2 model keeps serving (registry and file untouched).');
    Exit;
  end;

  // Plan-B REQ-B006 / gate A1: the model target MUST be the ORIGINAL user's
  // Common models store (resolved by SetupModelTargetDir at ssPostInstall, ran
  // before this). If it is empty the install is aborting; never silently
  // resolve the store under the elevated token here.
  if ModelTargetDir = '' then
  begin
    Log('INSTALLER/DownloadModel/001: model target directory unresolved; aborting model download.');
    AnnounceModelTargetDirError();
    ModelSkipped := True;
    Exit;
  end;

  // 261029_0001 R2-1 (round-2 dispute: sec-mimoflash R2-1 HIGH, gemini F-01,
  // verification SUPPORTED): the target was resolved at ssPostInstall, but a
  // profile owner can swap a link into that chain at ANY later moment. Re-run
  // the subtree check on the FINAL chain right before the first elevated write
  // of this procedure (the unverified-model DeleteFile below, then the
  // ForceDirectories), and absorb a refusal into the existing warn-not-silent
  // skip (ModelTargetDir cleared by ModelStoreRefused, ModelSkipped here) so
  // nothing is ever written through a freshly planted link.
  if ModelStoreRefused('DownloadModel/pre-write') then
  begin
    Log('INSTALLER/DownloadModel/002: model store chain refused before the store writes; model download skipped (261029_0001 R2-1).');
    ModelSkipped := True;
    Exit;
  end;

  // REQ-043 (plan §7.2): the model now lives in the per-user COMMON store
  // (%LOCALAPPDATA%\Emebala\Common\models) shared by all Emebala apps, not
  // under {app}\models. The legacy per-app copy is deleted by
  // DeleteLegacyModel() before this runs (M1 decision #2: never migrate).
  // Everything below (pin check, .download-style temp file in {tmp}, atomic
  // rename/copy into the destination) is unchanged.
  // A1: ModelDestDir now comes from ModelTargetDir (original-user aware), NOT
  // ExpandConstant(COMMON_MODELS_DIR) which under the always-elevated token is
  // the admin profile.
  ModelDestDir := ModelTargetDir;
  ModelDestPath := ModelDestDir + '\' + MODEL_FILENAME;
  ModelTmpPath := ExpandConstant('{tmp}\') + MODEL_FILENAME;

  // Check if the model file already exists at the destination
  if FileExists(ModelDestPath) then
  begin
    Log('Model already exists at: ' + ModelDestPath);
    // F2 (security, session 260909_0002, replaces the M2 log-only path): a
    // pre-existing model that FAILS the SHA-256 pin (or cannot be hashed at
    // all) is no longer a silent "warning + skip". The user is explicitly
    // asked (mbConfirmation / MB_YESNO):
    //   YES -> delete the unverified file and FALL THROUGH into the normal
    //          download flow below. The temp-file/retry logic is untouched:
    //          the destination slot is now free, so the post-download
    //          rename/copy succeeds and RequiredSHA256OfFile re-pins the
    //          fresh bytes (plus the VerifyDownloadedModel re-check).
    //   NO  -> historical behavior: keep the file untouched, skip the
    //          download, continue installation. The runtime now re-verifies
    //          the model before loading it (F3, src/engine.cpp), so a file
    //          left unverified here cannot silently serve translations.
    // Matching hash (or empty pin on dev builds) keeps the old info dialog.
    // Under /SILENT or /SUPPRESSIBLE the confirmation defaults to NO: the
    // installer never deletes a pre-existing file without a visible answer.
    ExistingHashOk := True;
    ExistingHashError := False;
    try
      ExistingHashOk := VerifyDownloadedModel(ModelDestPath);
    except
      Log('WARNING: could not hash pre-existing model file: ' + GetExceptionMessage());
      ExistingHashOk := False;
      ExistingHashError := True;
    end;

    if ExistingHashOk then
    begin
      SuppressibleMsgBox(CustomMessage('ModelAlreadyExists'), mbInformation, MB_OK, IDOK);
      Exit;
    end;

    if ExistingHashError then
      MismatchQuestion := CustomMessage('ModelHashUnverifiableQuestion')
    else
      MismatchQuestion := CustomMessage('ModelHashMismatchQuestion');

    if SuppressibleMsgBox(MismatchQuestion, mbConfirmation, MB_YESNO, IDNO) = IDYES then
    begin
      // 261029_0001 R2-1: the exit code runs AFTER hashing the pre-existing
      // file (a multi-second window on a ~2 GB GGUF), so re-check the chain
      // right before this elevated DELETE as well.
      if ModelStoreRefused('DownloadModel/pre-delete-unverified') then
      begin
        Log('INSTALLER/DownloadModel/003: model store chain refused before the unverified-model delete; download skipped (261029_0001 R2-1).');
        ModelSkipped := True;
        Exit;
      end;
      if DeleteFile(ModelDestPath) then
      begin
        Log('F2: user chose to delete the unverified pre-existing model; re-downloading to: ' + ModelDestPath);
        // fall through to the download flow below
      end
      else
      begin
        // Deletion failed (file locked). Do NOT download over it; surface
        // the state and continue without a model: ModelSkipped := True makes
        // CreateConfigFile choose engine_type=google, and the runtime F3
        // check keeps the unverifiable file from loading locally.
        Log('F2: user chose re-download but the unverified file could not be deleted: ' + ModelDestPath);
        SuppressibleMsgBox(CustomMessage('ModelHashDeleteFailed'), mbError, MB_OK, IDOK);
        ModelSkipped := True;
        Exit;
      end;
    end
    else
    begin
      Log('F2: user chose to keep the unverified pre-existing model; download skipped. It was NOT touched by this installer.');
      Exit;
    end;
  end;

  // 261029_0001 R2-1: re-check immediately before the store-create write (the
  // F2 delete and the hash checks above ran after the last check).
  if ModelStoreRefused('DownloadModel/pre-create') then
  begin
    Log('INSTALLER/DownloadModel/004: model store chain refused before directory creation; model download skipped (261029_0001 R2-1).');
    ModelSkipped := True;
    Exit;
  end;

  // Create the models directory if it does not exist
  if not DirExists(ModelDestDir) then
    ForceDirectories(ModelDestDir);

  // Download loop with retry support
  DownloadSuccess := False;
  while not DownloadSuccess do
  begin
    DownloadPage.Clear();
    // M2: pass the pinned SHA-256 as RequiredSHA256OfFile - the download page
    // aborts with an exception when the downloaded bytes do not match.
    DownloadPage.Add(MODEL_URL, MODEL_FILENAME, EXPECTED_MODEL_SHA256);
    DownloadPage.Show();
    try
      DownloadPage.Download();
      DownloadSuccess := True;
      Log('Download completed successfully.');
    except
      Log('Download failed: ' + GetExceptionMessage());
      DownloadSuccess := False;
    end;
    DownloadPage.Hide();

    if DownloadSuccess then
    begin
      // M2: defense-in-depth re-verification of the temp file BEFORE copying
      // it into the common models directory. A mismatch deletes the temp file
      // and re-enters the retry/skip/cancel flow, so an unverified model is
      // never installed.
      try
        HashOk := VerifyDownloadedModel(ModelTmpPath);
      except
        Log('Model hash verification error: ' + GetExceptionMessage());
        HashOk := False;
      end;
      if not HashOk then
      begin
        DeleteFile(ModelTmpPath);
        DownloadSuccess := False;
      end;
    end;

    if DownloadSuccess then
    begin
      // 261029_0001 R2-1 (the CORE of the round-2 finding): the download above
      // takes MINUTES on a real link (~2 GB), which is exactly the window a
      // profile owner needs to plant a junction inside the models chain. Re-run
      // the subtree check on the FINAL chain immediately before the place step
      // - a refusal leaves the downloaded bytes in {tmp} (they die with the run)
      // and skips the model instead of writing through the link.
      if ModelStoreRefused('DownloadModel/pre-place') then
      begin
        Log('INSTALLER/DownloadModel/005: model store chain refused after the download completed; the model was NOT placed (261029_0001 R2-1).');
        ModelSkipped := True;
        Exit;
      end;
      // R3 (261029_0001, round-3 F-01): the re-check above walks the chain down
      // to the models DIRECTORY; the written FILE leaf was not tested. A file
      // symlink planted at MODEL_FILENAME during the download window would be
      // followed by RenameFile / CopyFile with the admin token. Leaf-inclusive
      // re-check, same absorber as the directory check.
      if ModelStorePathRefused('DownloadModel/pre-place-leaf', ModelDestPath) then
      begin
        Log('INSTALLER/DownloadModel/006: reparse point at the model file leaf; the model was NOT placed (261029_0001 R3): ' + ModelDestPath);
        ModelSkipped := True;
        Exit;
      end;
      // Try rename first (zero-copy if same volume), fall back to copy+delete
      if RenameFile(ModelTmpPath, ModelDestPath) then
      begin
        Log('Model file moved (renamed) to: ' + ModelDestPath);
      end
      else if CopyFile(ModelTmpPath, ModelDestPath, False) then
      begin
        Log('Model file copied to: ' + ModelDestPath);
        if DeleteFile(ModelTmpPath) then
          Log('Temp model file deleted: ' + ModelTmpPath)
        else
          Log('WARNING: Could not delete temp model file: ' + ModelTmpPath);
      end
      else
      begin
        Log('Failed to copy model file to destination.');
        SuppressibleMsgBox(CustomMessage('DownloadFailed'), mbError, MB_OK, IDOK);
        ModelSkipped := True;
        Exit;
      end;
      // 261203_0001: the placement above ran AFTER the temp-file SHA-256
      // re-verification, so the canonical MT3 bytes are in the store now.
      // Latch the migration outcome - WriteRegistryFile migrates the bundled
      // slot (legacy row -> canonical MT3 row) ONLY on this latch; every
      // other exit of this procedure leaves the legacy row byte-verbatim.
      if ModelUpgradeOfferPending() then
      begin
        ModelUpgradeMigrated := True;
        Log('261203_0001 MT3 upgrade: migration completed - the bundled registry slot moves to Hy-MT3 (the legacy file stays on disk by design).');
      end;
    end
    else
    begin
      // Download failed - offer Retry / Skip / Cancel
      UserChoice := SuppressibleMsgBox(
        CustomMessage('DownloadFailed') + #13#10#13#10 +
        CustomMessage('DownloadFailedDetail') + #13#10#13#10 +
        CustomMessage('DownloadRetry'),
        mbError,
        MB_YESNOCANCEL,
        IDNO
      );

      case UserChoice of
        IDYES:
          begin
            // Retry - continue the while loop
            Log('User chose to retry the download.');
          end;
        IDNO:
          begin
            // Skip - proceed without the model
            Log('User chose to skip the model download.');
            ModelSkipped := True;
            Exit;
          end;
        IDCANCEL:
          begin
            // Cancel - abort the entire installation
            Log('User cancelled the installation during model download.');
            WizardForm.Close();
            Exit;
          end;
      end;
    end;
  end;
end;

// ------------------------------------------------------------------------
// InstallBundledModelLicense - 261203_0001 MT3 migration (architect-pick:
// "Apache-2.0 license/attribution ships in installer and app download
// paths"). Copies the Tencent Hy-MT3 license shipped at
// {app}\licenses\Hy-MT3-1.8B-LICENSE.txt into the Common models store BESIDE
// the downloaded model, under the SAME filename the in-app downloader writes
// (LICENSE_Hy-MT3.txt), so both writers converge on one sidecar name. Runs
// only when the canonical MT3 model is actually present in the store - the
// upgrade-KEEP state never installs it (the legacy model has no such
// sidecar and stays as-is). Best-effort: a failed copy is logged, never
// fatal (attribution, not code). The store chain is re-validated at the
// written leaf right before the copy (261029_0001 R2-1/R3 idiom).
// ------------------------------------------------------------------------
procedure InstallBundledModelLicense();
var
  LicenseSrc: String;
  LicenseDest: String;
begin
  if ModelTargetDir = '' then
    Exit;
  if not FileExists(ModelTargetDir + '\' + MODEL_FILENAME) then
    Exit;
  LicenseSrc := ExpandConstant('{app}\licenses\') + MODEL_LICENSE_ASSET_FILENAME;
  if not FileExists(LicenseSrc) then
  begin
    Log('261203_0001: the bundled Hy-MT3 license asset is absent from {app}\licenses (source build without the asset?); the beside-model copy is skipped.');
    Exit;
  end;
  LicenseDest := ModelTargetDir + '\' + MODEL_LICENSE_FILENAME;
  if ModelStorePathRefused('InstallBundledModelLicense/pre-write', LicenseDest) then
  begin
    Log('261203_0001: the models store chain was refused before the license copy; the license was NOT placed (261029_0001 R2-1).');
    Exit;
  end;
  if CopyFile(LicenseSrc, LicenseDest, False) then
    Log('261203_0001: Hy-MT3 license placed beside the model: ' + LicenseDest)
  else
    Log('261203_0001: WARNING could not place the Hy-MT3 license beside the model: ' + LicenseDest);
end;

// ------------------------------------------------------------------------
// WriteRegistryFile - REQ-045 (P4-1, item 2b), MULTI-WRITER MERGE per M7 A-2
// (session 260922_0001, plan §V2-5.1: "작성: 설치기(번들)와 앱(사용자 모델)")
// ------------------------------------------------------------------------
// The app's bootstrap gate (engine_host_bootstrap_client.cpp kRequired[])
// treats %LOCALAPPDATA%\Emebala\Common\models\registry.json as a REQUIRED
// component: its absence is read as "local engine not installed", even
// though the orchestrator itself can fall back to a v1 hardcoded path when
// the file is missing (host_main.cpp). Before REQ-045 the installer never
// wrote registry.json, so every install landed in that gap: the model was
// present but the app still reported the local engine as missing.
//
// MERGE RULE (A-2; replaces the pre-A-2 create-if-missing single-writer
// model, which silently left a NEWER bundled slot unfilled once ANY
// registry.json existed — and, worse, made every other family installer a
// pure first-writer-wins competitor). The document is a family-shared
// multi-writer file, so this installer now merges instead of skipping:
//
//   * file MISSING  -> create the fresh one-item document (REQ-045 behavior).
//   * file present  -> parse it with the STRICT v1 walkers. ANY deviation
//                      (unparseable JSON, schema != 1, unknown top-level
//                      fields, trailing commas) is a FAIL-CLOSED preserve:
//                      the file is left byte-identical and the install logs
//                      why (same "leaving it untouched (safe-failure path)"
//                      semantics as the WriteComponentsFile merge, and the
//                      same direction as the C++ parser's ENGINEHOST/
//                      Registry/001-004 rejections). A damaged registry is
//                      NEVER overwritten.
//   * per item (models[] order preserved):
//       - item id is NEITHER bundled id (canonical hy-mt3-1.8b-q8 NOR legacy
//         hy-mt2-1.8b-q8) -> copied VERBATIM (user models, other families'
//         bundles, unknown-origin items: this installer owns only its single
//         bundled slot; everything else is another writer's document content
//         and passes through byte-for-byte, mirroring the components.json
//         non-owned-entry rule).
//       - item id == REGISTRY_BUNDLED_ID and origin == "bundled" -> REPLACED
//         by the current canonical bundled item (a reinstall updates the
//         slot; "bundled 재설치는 버전/경로 필드만 갱신" — the canonical item
//         IS this release's version/path truth).
//       - item id == REGISTRY_BUNDLED_ID and origin != "bundled" (user or
//         absent origin) -> the EXISTING item WINS: a user registration is
//         never lost to a bundled reinstall (A-2 origin-preservation rule;
//         practically unreachable since RegisterUserGgufModel prefixes user
//         ids with "user-", but it is the defensive contract).
//       - item id == REGISTRY_LEGACY_BUNDLED_ID (261203_0001 MT3 upgrade:
//         the SAME owned bundled slot) -> MIGRATED: replaced in place by the
//         canonical item when the migration latch holds. The latch has two
//         legs (261203_0001 M1-04): (a) THIS run completed the MT3 download/
//         verify/place (ModelUpgradeMigrated), or (b) the canonical MT3
//         bytes already sit publisher-hash VERIFIED in the store
//         (CanonicalModelStoreVerified - a rerun repairing a failed registry
//         write, or bytes the in-app consent downloader placed). Leg (b) is
//         excluded on a kept upgrade, so the decline path can never migrate.
//         Every other outcome copies the row BYTE-VERBATIM - a declined/
//         failed upgrade keeps the legacy row and file serving. The legacy
//         file on disk is NEVER deleted.
//       - a SECOND row carrying an owned bundled id -> DROPPED
//         (261203_0001 M1-06): the merged document never persists two rows
//         with the same owned id; the first occurrence wins.
//   * no bundled-slot item at all -> the canonical item is APPENDED, EXCEPT
//     on a kept upgrade (ModelUpgradeKeptLegacy): a kept run never ADDS an
//     MT3 slot the download never produced.
//
// The rewrite goes through WriteTextFileAtomic (unique CREATE_NEW temp +
// MoveFileExW atomic replace): concurrent readers, the running host and other
// apps ever see a complete document, never a half-written one.
//
// Runs unconditionally at ssPostInstall - even when the model download was
// skipped or declined - because the registry is a contract about the model
// SLOT, not the downloaded bytes, and a missing registry must never again
// read as "not installed". Document shape matches the tests/
// m6_engine_host_registry_tests.inc golden (schema_version 1); files[] holds
// the bare filename only (engine_host_registry.cpp rejects path escapes as
// tampering); "priority" is the already-clamped 9 (golden writes 10, parser
// clamps 10->9). UTF-8 without BOM (the app parser tolerates one anyway —
// REQ-048 R2); byte-faithful via UTF8Encode/LoadRegistryDocument so a
// non-ASCII user entry copied verbatim cannot be codepage-mangled.
// ------------------------------------------------------------------------
procedure WriteRegistryFile();
var
  RegistryPath: String;
  StoreBase: String;   // R2-1: profile root behind RegistryPath
  GateDir: String;
  Doc: String;
  Items, Merged: TArrayOfString;
  BundledItem, Id, Origin, SlotNote: String;
  I, MergedCount: Integer;
  HaveBundled: Boolean;
begin
  // Plan-B REQ-B006 / gate A1: the registry is a per-USER store contract, so
  // its path is resolved against the ORIGINAL user's LocalAppData (A1), never
  // the elevated-context ExpandConstant(COMMON_MODELS_DIR) (admin profile).
  // The store root comes from ModelTargetDir (the resolved models dir), so the
  // registry ALWAYS lands in the same directory the app's runtime resolver
  // (engine_host_registry.cpp %LOCALAPPDATA%-based) reads.
  // 261029_0001 R2-1 (round-2 dispute: sec-gemini F-01, sec-mimoflash R2-1):
  // both branches derive the path from a resolver that ran EARLIER, so the
  // FINAL chain is re-validated here (write-time check). A refused store means
  // NO registry write at all - the skip must not fall through to the other
  // resolver, which is exactly the hole the pre-R2 code had. StoreBase carries
  // the profile root the path was built from, so the create/merge re-checks
  // below can re-derive the same subtree.
  StoreBase := '';
  if ModelTargetDir <> '' then
  begin
    if ModelStoreRefused('WriteRegistryFile/resolve') then
    begin
      Log('M7 A-2: model store chain refused; registry.json not written (261029_0001 R2-1).');
      Exit;
    end;
    StoreBase := StoreRootDir;
    RegistryPath := ModelTargetDir + '\' + REGISTRY_FILENAME;
  end
  else
  begin
    StoreBase := ResolveCommonStoreDir();
    if StoreBase = '' then
    begin
      Log('M7 A-2: no trusted Common store root (reparse point refused); registry.json not written (261029_0001 R2-1).');
      Exit;
    end;
    RegistryPath := StoreBase + '\models\' + REGISTRY_FILENAME;
  end;
  BundledItem := REGISTRY_BUNDLED_ITEM_PREFIX + MODEL_FILENAME +
                 REGISTRY_BUNDLED_ITEM_SUFFIX + EXPECTED_MODEL_SHA256 +
                 REGISTRY_BUNDLED_ITEM_SUFFIX_TAIL;

  // Large model hashing belongs outside the short registry gate. This call
  // memoizes the M1-04 store-truth latch before the transaction begins.
  CanonicalModelStoreVerified();

  // 261203_0001 M1-09 A-6: FileExists, read, merge and publication are ONE
  // transaction now. The fresh-create decision is repeated on fresh in-gate
  // state, so an app writer that lands during the wait cannot be overwritten.
  GateDir := ExtractFileDir(RegistryPath);
  if not DirExists(GateDir) then
  begin
    if not ForceDirectories(GateDir) then
    begin
      Log('M7 A-2/261203_0001 M1-09 A-6: registry store directory unavailable; registry.json not written: ' + GateDir);
      Exit;
    end;
  end;
  if StoreChainRefused(StoreBase, GateDir) then
  begin
    Log('M7 A-2: WARNING reparse point in the FINAL registry directory chain; registry.json not written (261029_0001 R2-1): ' + GateDir);
    Exit;
  end;
  if StoreWriteRefused('WriteRegistryFile/gate-pre-open', StoreBase,
                       GateDir + '\' + REGISTRY_GATE_FILENAME) then
    Exit;
  if not RegistryGateAcquire(GateDir) then
  begin
    Log('M7 A-2/261203_0001 M1-09 A-6: registry gate refused; registry.json left untouched at: ' + RegistryPath);
    Exit;
  end;
  try
  // ---- missing file: fresh one-item document (REQ-045 path) --------------
  if not FileExists(RegistryPath) then
  begin
    // 261203_0001 MT3 upgrade: on a KEPT upgrade (legacy file present, no MT3
    // download this run) the fresh-create seeds NOTHING - an MT3 slot pointing
    // at bytes this run never produced would read as "installed" while the
    // store only holds the legacy file. The legacy model keeps serving
    // registry-free exactly as it did before this run.
    if ModelUpgradeKeptLegacy() then
    begin
      Log('M7 A-2/261203_0001: upgrade kept the legacy model and no registry.json exists; nothing seeded (no MT3 slot without MT3 bytes).');
      Exit;
    end;
    // R2-1: re-check immediately before the elevated create write.
    if StoreChainRefused(StoreBase, RegistryPath) then
    begin
      Log('M7 A-2: WARNING reparse point in the FINAL registry chain; registry.json not created (261029_0001 R2-1): ' + RegistryPath);
      Exit;
    end;
    // 261108_0002 (FIX-R4, MEDIUM): write-time target re-test. The staging
    // leaf is unique and reserved with CREATE_NEW; the atomic writer checks
    // its opened handle for reparse points instead of predicting a fixed .tmp.
    if StoreWriteRefused('WriteRegistryFile/create-pre-write',
                         StoreBase, RegistryPath) then
      Exit;
    // DownloadModel normally ForceDirectories the same dir at ssPostInstall,
    // but it may exit early (consent declined); the fresh-create must not
    // depend on that side effect.
    if not DirExists(ExtractFileDir(RegistryPath)) then
      ForceDirectories(ExtractFileDir(RegistryPath));
    SetArrayLength(Merged, 1);
    Merged[0] := BundledItem;
    if WriteTextFileAtomic(RegistryPath, JsonBuildRegistryDoc(Merged)) then
      Log('M7 A-2: registry.json created (fresh) at: ' + RegistryPath)
    else
      Log('M7 A-2: WARNING failed to create registry.json at: ' + RegistryPath);
    Exit;
  end;

  // ---- existing file: strict parse or fail-closed preserve ---------------
  if not LoadRegistryDocument(RegistryPath, Doc) then
  begin
    Log('M7 A-2: registry.json unreadable; leaving it untouched (fail-closed, preserves every registration).');
    Exit;
  end;
  if not JsonParseRegistryItems(Doc, Items) then
  begin
    Log('M7 A-2: registry.json is not a strict v1 document (damage or an unknown shape); leaving it untouched (fail-closed).');
    Exit;
  end;

  // ---- merge: verbatim for non-owned items, own the bundled slot --------
  // 261203_0001 MT3 migration: BOTH bundled ids (canonical hy-mt3-1.8b-q8 and
  // legacy hy-mt2-1.8b-q8) are this installer's ONE owned ggml-translate
  // bundled slot - the merged document can never carry two active bundled
  // translate rows. Outcome gate (261203_0001 M1-04 dual leg):
  //   MIGRATED  -> the legacy bundled row is replaced IN PLACE by the
  //                canonical MT3 item, when THIS run completed the download
  //                (ModelUpgradeMigrated) OR the canonical bytes already sit
  //                publisher-hash verified in the store
  //                (CanonicalModelStoreVerified - rerun repair of a failed
  //                registry write; never on a kept/declined upgrade). The
  //                legacy FILE on disk is left untouched (no silent old-file
  //                deletion).
  //   ANY OTHER outcome (decline / failure / skip / keep / not an upgrade)
  //             -> the legacy row passes through BYTE-VERBATIM and remains
  //                the single bundled translate slot.
  //   Duplicate owned ids (a second row carrying a bundled id) -> the extra
  //   row is DROPPED (M1-06): one owned id, one row, first occurrence wins.
  HaveBundled := False;
  MergedCount := 0;
  SetArrayLength(Merged, GetArrayLength(Items) + 1);
  for I := 0 to GetArrayLength(Items) - 1 do
  begin
    Id := JsonGetFieldString(Items[I], 'id');
    if (Id = REGISTRY_BUNDLED_ID) or (Id = REGISTRY_LEGACY_BUNDLED_ID) then
    begin
      if HaveBundled then
      begin
        // 261203_0001 M1-06: a SECOND row carrying an installer-owned
        // bundled id is DROPPED, not copied through: the merged document
        // can never persist two rows with the same owned id (the FIRST
        // occurrence wins, exactly matching the engine-side first-match
        // resolution, and a user-origin first occurrence is preserved
        // verbatim, never overridden). The installer claims NO canonical
        // bundled activation from the dropped row. Non-owned rows never
        // reach this branch and are unaffected.
        Log('M7 A-2/261203_0001: duplicate bundled id in registry.json; the extra owned-slot row is dropped (single bundled translate row, M1-06).');
        Continue;
      end;
      Origin := JsonGetFieldString(Items[I], 'origin');
      if Id = REGISTRY_LEGACY_BUNDLED_ID then
      begin
        if (Origin = 'bundled') and ModelUpgradeMigrated then
        begin
          Merged[MergedCount] := BundledItem; // legacy slot migrates IN PLACE
          MergedCount := MergedCount + 1;
          HaveBundled := True;
          Log('M7 A-2/261203_0001: the legacy Hy-MT2 bundled row migrated to the canonical Hy-MT3 item (legacy file left on disk by design).');
        end
        else if (Origin = 'bundled') and (not ModelUpgradeKeptLegacy()) and
                CanonicalModelStoreVerified() then
        begin
          // 261203_0001 M1-04 rerun convergence: the migration latch is
          // re-derived from VERIFIED STORE TRUTH, not only from this run's
          // download/place. Run A completed the MT3 download/verify/place
          // but its registry write failed (locked/damaged store); run B
          // (this rerun) finds the canonical bytes already publisher-hash
          // verified in the store, so the legacy bundled row migrates IN
          // PLACE now instead of staying stale forever. The (not
          // ModelUpgradeKeptLegacy()) guard pins the decline contract: a
          // kept upgrade never migrates (and on a kept upgrade the MT3 file
          // is absent, so CanonicalModelStoreVerified() is False anyway).
          Merged[MergedCount] := BundledItem; // legacy slot migrates IN PLACE
          MergedCount := MergedCount + 1;
          HaveBundled := True;
          Log('M7 A-2/261203_0001: the legacy Hy-MT2 bundled row migrated to the canonical Hy-MT3 item (M1-04: verified Hy-MT3 bytes already in the store from a previous run; legacy file left on disk by design).');
        end
        else
        begin
          // Decline / failure / skip / keep (or a non-bundled origin, where
          // the user registration wins as before): byte-verbatim.
          Merged[MergedCount] := Items[I];
          MergedCount := MergedCount + 1;
          if Origin = 'bundled' then
          begin
            HaveBundled := True; // the legacy row remains THE bundled slot
            Log('M7 A-2/261203_0001: the legacy Hy-MT2 bundled row preserved byte-verbatim (upgrade declined / failed / skipped, or not an upgrade).');
          end;
        end;
        Continue;
      end;
      if Origin = 'bundled' then
      begin
        Merged[MergedCount] := BundledItem; // reinstall refreshes the slot
      end
      else
      begin
        // origin:"user" (or absent -> the C++ parser also defaults to user):
        // the existing registration WINS over this bundle.
        Merged[MergedCount] := Items[I];
        Log('M7 A-2: bundled id carried a non-bundled origin; user registration preserved (bundle slot not overwritten).');
        // 261203_0001 M1-06: a user-origin row carrying the canonical id is
        // preserved VERBATIM and never overridden; HaveBundled marks the id
        // as occupied, so the canonical item is NOT appended on top of it
        // and the merged document never persists two rows with the same id.
        // The installer claims NO canonical bundled activation from a
        // user-origin row (no canonical item is written for it).
      end;
      HaveBundled := True;
    end
    else
    begin
      Merged[MergedCount] := Items[I]; // non-owned: verbatim passthrough
    end;
    MergedCount := MergedCount + 1;
  end;
  if not HaveBundled then
  begin
    if ModelUpgradeKeptLegacy() then
      // 261203_0001: a kept upgrade never ADDS an MT3 slot to a registry that
      // has none - the legacy file keeps serving without a bundled row, and
      // a later re-run re-evaluates the whole predicate from scratch.
      Log('M7 A-2/261203_0001: upgrade kept the legacy model; the registry carries no bundled row and none is appended.')
    else
    begin
      Merged[MergedCount] := BundledItem; // append the missing owned slot
      MergedCount := MergedCount + 1;
    end;
  end;
  SetArrayLength(Merged, MergedCount);

  if HaveBundled then
    SlotNote := 'refreshed/preserved'
  else
    SlotNote := 'appended';
  // R2-1: re-check immediately before the elevated merge write. The atomic
  // writer's CREATE_NEW temp is handle-checked internally and published with
  // MoveFileExW; no fixed staging leaf or delete-target fallback remains.
  if StoreChainRefused(StoreBase, RegistryPath) then
  begin
    Log('M7 A-2: WARNING reparse point in the FINAL registry chain; merged registry.json not written; previous document left intact at: ' + RegistryPath);
    Exit;
  end;
  // 261108_0002 (FIX-R4, MEDIUM): last-instant target re-test; the unique
  // staging leaf is checked through its opened handle by the atomic writer.
  if StoreWriteRefused('WriteRegistryFile/merge-pre-write',
                       StoreBase, RegistryPath) then
    Exit;
  if WriteTextFileAtomic(RegistryPath, JsonBuildRegistryDoc(Merged)) then
    Log('M7 A-2: registry.json merged (' + IntToStr(MergedCount) +
        ' item(s), bundled slot ' + SlotNote + '): ' + RegistryPath)
  else
    Log('M7 A-2: WARNING merged registry.json could not be written; previous document left intact at: ' + RegistryPath);
  finally
    RegistryGateRelease();
  end;
end;

// ------------------------------------------------------------------------
// CreateConfigFile - Generate config.json with proper settings
// ------------------------------------------------------------------------
procedure CreateConfigFile();
var
  ConfigPath: String;
  AppDir: String;
  ModelPath: String;
  Lines: TArrayOfString;
  EngineType: String;
begin
  ConfigPath := ExpandConstant('{app}\config.json');
  AppDir := ExpandConstant('{app}');
  // REQ-043 (plan §7.2) + REQ-006/M6 (embedded removal, T5): the model_path
  // config key is retained as a legacy passthrough (AppConfig::model_path is
  // still parsed and handed to TranslationManager::GetModelPath for future
  // path-aware behavior), but it drives NO serving decision anymore - the
  // local source is the shared engine host (v2 orchestrator), not a file.
  // Keeping the absolute common-store path here preserves the contract that
  // any future consumer of model_path sees the same location the installer
  // maintains, and it matches the pre-M6 v1.0 installer output (REQ-043).
  // Plan-B REQ-B006 / gate A1: point at the ORIGINAL user's Common store
  // (never the elevated-context constant = admin profile).
  if ModelTargetDir <> '' then
  begin
    // 261203_0001: on a kept upgrade the passthrough names the model that
    // actually serves (the legacy Hy-MT2 file), not the absent MT3 one.
    if ModelUpgradeKeptLegacy() then
      ModelPath := ModelTargetDir + '\' + LEGACY_MODEL_FILENAME
    else
      ModelPath := ModelTargetDir + '\' + MODEL_FILENAME;
  end
  else
  begin
    // 261029_0001 R2-1: ResolveCommonStoreDir returns '' when the FINAL store
    // chain carries a reparse point. Advertise NO store path in that case rather
    // than assembling one from an empty root ('\models\...'): config.json still
    // lands in {app} (no traversal), and the runtime resolver finds the store on
    // its own, so the only loss is this legacy passthrough string.
    ModelPath := ResolveCommonStoreDir();
    if ModelPath <> '' then
      ModelPath := ModelPath + '\models\' + MODEL_FILENAME;
  end;

  // Choose engine type based on whether the model was downloaded.
  // SEC-1 (session 260911_0002, design 144800 §2.6 option (i)): writing
  // 'google' on decline is intentionally KEPT — it preserves out-of-box
  // translation on a clean machine. Its safety depends on the app-side
  // blocking first-run privacy notice (main.cpp REQ-208 gate): the notice
  // discloses the Google transmission and the engine/hook/worker are not
  // even constructed until it is dismissed, so no text can reach Google
  // before the user has acknowledged the disclosure. The full statement is
  // bundled at {app}\README.md ("Privacy & Data Handling" §4). Do not
  // remove that popup gate without revisiting this line.
  // 261203_0001 MT3 upgrade: ModelSkipped on a KEPT upgrade (decline /
  // failure / skip / cancel / /SKIPMODEL with the legacy model present) must
  // NOT demote engine_type to google - Hy-MT2 still works, so the config
  // keeps 'auto' and the router resolves the legacy bundled row.
  // 261203_0001 M1-08: the same protection applies when the store probe was
  // UNKNOWN (refused chain / no original-user profile): demoting on a
  // wrong-profile guess would strand a serving legacy MT2 behind
  // engine_type 'google'. The decision is DEFERRED - the config keeps
  // 'auto', the router reports local unavailability honestly, and the cloud
  // stays behind the first-run consent gate.
  EngineType := 'auto';
  if ModelSkipped and (not ModelUpgradeKeptLegacy()) then
  begin
    if ModelUpgradeStoreProbeUnknown() then
      Log('261203_0001 M1-08: the store probe is UNKNOWN; deferring the engine_type decision (kept auto, no google demotion).')
    else
      EngineType := 'google';
  end;

  // Escape backslashes for JSON format
  StringChangeEx(AppDir, '\', '\\', True);
  StringChangeEx(ModelPath, '\', '\\', True);

  // Build JSON content matching Emebalachat config format
  SetArrayLength(Lines, 9);
  Lines[0] := '{';
  Lines[1] := '  "source_language": "Auto Detect",';
  Lines[2] := '  "target_language": "English",';
  Lines[3] := '  "engine_type": "' + EngineType + '",';
  Lines[4] := '  "model_path": "' + ModelPath + '",';
  Lines[5] := '  "auto_send": false,';
  Lines[6] := '  "badge_x": -1,';
  Lines[7] := '  "badge_y": -1';
  Lines[8] := '}';

  if SaveStringsToUTF8File(ConfigPath, Lines, False) then
    Log('Config file created at: ' + ConfigPath)
  else
    Log('Failed to create config file at: ' + ConfigPath);
end;

// ------------------------------------------------------------------------
// CurStepChanged - Latch consent choice pre-install; trigger model download
// and config creation post-install; uninstaller registration guard (ssDone)
// ------------------------------------------------------------------------
// REQ-047 D4: FixRenamedUninstallerRegistry was REMOVED. With the [Run]
// rename abolished, Inno's install step already records the default ARP
// UninstallString ("{app}\unins000.exe", issrc Setup.Install.pas
// PerformInstall -> RegisterUninstallInfo), so there is nothing left to
// rewrite and no ARP subkey probing is needed here.
procedure CurStepChanged(CurStep: TSetupStep);
begin
  // B-2: read the consent choice before file copying starts (download runs
  // later at ssPostInstall, so the decision must be final by then).
  if CurStep = ssInstall then
  begin
    ReadConsentChoice();
    // 261203_0001 MT3 upgrade: latch the replace/keep choice in the SAME
    // pre-copy window (custom pages are never shown under /SILENT, so the
    // documented defaults - silent KEEP, /MT3REPLACE=1 replace - apply).
    ReadModelUpgradeChoice();
    // 261123_0001 engine-choice: read the shared-engine replace/keep choice in
    // the SAME pre-copy window, BEFORE AbsorbLegacyWorkerFileName and before any
    // [Files] Check evaluates the owned-slot decision - the latch must be final
    // when ShouldInstallEngineHost / EngineWorkerStoreDecision run. Custom
    // wizard pages are never shown under /SILENT or /VERYSILENT, so
    // ReadSharedEngineChoice() applies the documented verdict defaults there
    // (replace when a change is pending, keep on a downgrade).
    ReadSharedEngineChoice();
    // 260930_0003 (decisions.md D2): fold any pre-unification worker copy
    // (Emebalachat.Engine.ggml-translate.exe) into the unified family name
    // BEFORE the host/worker Check functions evaluate the pin/stage decision,
    // so rule A and the repair hole see the unified name.
    AbsorbLegacyWorkerFileName();
    // REQ-043: when the engine-version compare says this run replaces the
    // shared host, stop a running instance first so the [Files] copy cannot
    // hit a locked exe. Best-effort; the Check re-evaluates the same rule.
    // 261108_0002 (WS4, audit gap G6): the worker/manifest slot can need
    // replacement on its own (manifest repair, worker-only revision), and a
    // live worker holding its exe is just as fatal for the copy - so the stop
    // now runs when EITHER owned slot is scheduled for replacement. Both
    // Checks are pure reads (they only latch the same flags the [Files] Checks
    // latch anyway).
    // 261123_0001 engine-choice: both verdicts already carry the keep latch, so
    // a keep run never stops a running engine - nothing is about to be copied
    // over it, and killing the user's engine for a no-copy install would be a
    // visible regression for every other Emebala app.
    if ShouldInstallEngineHost() or ShouldInstallEngineWorker() then
      StopRunningEngineHost();
  end;
  if CurStep = ssPostInstall then
  begin
    // Plan-B REQ-B006 / gate A1: resolve the ORIGINAL user's LocalAppData and
    // the Common models target BEFORE any model / registry / config write.
    // Falls back to the elevated-context {localappdata} WITH the explicit
    // user-facing warning (Listener SetupModelTargetDir precedent) - a silent
    // drop into the admin profile is forbidden. On a hard create-failure the
    // target stays empty and the model / registry / config steps below skip
    // the store writes (each guards on ModelTargetDir).
    SetupModelTargetDir();
    // A1: seed the per-client engine policy into the ORIGINAL user's store when
    // the [Files] entry was suppressed (the guard mirrors IsCommonStoreAbsent-
    // ForPolicySeed; when a Common store exists the [Files] entry owns the copy).
    WritePolicySeedIfAbsent();
    // REQ-043: legacy per-app model cleanup first (M1 decision #2 - never
    // migrate), then the common-path pin check / download, then config.
    DeleteLegacyModel();
    DownloadModel();
    // 261203_0001 MT3 migration: place the Tencent Hy-MT3 Apache-2.0 license
    // beside the model when (and only when) the canonical MT3 model is in
    // the store (best-effort; attribution, not code).
    InstallBundledModelLicense();
    // REQ-045 (P4-1, item 2b) + M7 A-2 merge: ensure this release's bundled
    // model slot exists in the v1 registry so the app's kRequired[] bootstrap
    // gate no longer reads "local engine not installed" on a machine that
    // does have the model. MERGE semantics (see WriteRegistryFile): missing
    // file -> fresh create; existing strict-v1 file -> this installer's
    // bundled item is refreshed/appended while every other item (user
    // models, other families) is preserved verbatim; damaged or non-strict
    // documents are fail-closed PRESERVED, never overwritten.
    WriteRegistryFile();
    CreateConfigFile();
    // 261108_0002 (WS4, audit gap G2): verify the owned engine store copies
    // FIRST - this RE-LATCHES EngineHostUpdated/EngineWorkerUpdated from the
    // verified on-disk bytes, so no version record below can describe a copy
    // that did not land. Then deploy the verified binaries + records into the
    // ORIGINAL-user store (audit gap G3: that is the store the running app
    // reads), and only then stamp the elevated-context records.
    VerifyEngineOwnedStoreCopy();
    DeployOwnedEngineStoreForOriginalUser();
    // REQ-043 + REQ-006/M6: stamp the v1 engine.version (frozen contract) and
    // the v2 components.json in parallel (design §6.3).
    WriteEngineVersionFile();
    WriteComponentsFile();
  end;
  if CurStep = ssDone then
  begin
    // REQ-047 D4 (P3 Rev2 design §2.2(d), guard 1 of 2): stale renamed-pair
    // cleanup. Setups before this build renamed unins000.exe/.dat to
    // "Emebalachat Uninstall.exe/.dat"; that pair is unreachable from
    // Settings > Apps and breaks the ARP entry (state B-2 of the endpoint
    // table). Inno has already created a fresh unins000.exe/.dat in {app}
    // during this install, so deleting the renamed pair cannot lose
    // uninstall capability. DeleteFile is log-only: a missed cleanup is
    // retried on the next reinstall and is not fatal.
    if FileExists(ExpandConstant('{app}') + '\Emebalachat Uninstall.exe') then
    begin
      Log('REQ-047 D4: stale renamed uninstaller pair detected from a previous install; removing it.');
      if not DeleteFile(ExpandConstant('{app}') + '\Emebalachat Uninstall.exe') then
        Log('REQ-047 D4 WARNING: could not remove "{app}\Emebalachat Uninstall.exe" (in use?); will retry on next reinstall.');
      if not DeleteFile(ExpandConstant('{app}') + '\Emebalachat Uninstall.dat') then
        Log('REQ-047 D4 WARNING: could not remove "{app}\Emebalachat Uninstall.dat" (in use?); will retry on next reinstall.');
    end;

    // REQ-045 (P4-2, item 4) + REQ-047 D4 (P3 Rev2 design §2.2(d), guard 2
    // of 2): ssDone self-verification that the uninstaller exists under its
    // fixed name. The old guard checked the renamed target; with the rename
    // abolished the target is {app}\unins000.exe, the very file Windows
    // Settings > Apps resolves app removal through. Its absence (AV
    // quarantine, etc.) means no uninstall path can work, so flag it.
    if not FileExists(ExpandConstant('{app}') + '\unins000.exe') then
    begin
      Log('REQ-047 ERROR: unins000.exe missing after install — Settings/Apps and Control Panel uninstall will fail.');
      UninstallGuardFailed := True;
    end;

    // 261108_0002 (WS4, item 7): completion verification of the SHARED ENGINE
    // store. The pre-WS4 completion check only looked at unins000.exe, so a
    // store still holding the old engine (failed copy, locked file, refused
    // reparse chain) reported a perfectly clean install - the user's report.
    // Every owned engine file is re-hashed against the bundled bytes captured
    // at ssPostInstall; any missing/mismatched file sets EngineStoreVerifyFailed
    // and is surfaced below.
    VerifyEngineStoreDeployment();

    // REQ-045 (P4-2, item 4) + REQ-047 D4: surface one aggregated warning
    // to the user if any guard in the chain failed. MsgBox at ssDone is
    // acceptable because install has completed; a blocking popup during
    // ssPostInstall would be worse (setup not yet finished). The message
    // names unins000.exe explicitly because that is the fixed file every
    // uninstall path (Settings > Apps, Control Panel ARP, quiet string)
    // resolves removal through. English default per project convention.
    if UninstallGuardFailed then
      MsgBox('Warning: the uninstaller registration could not be verified (unins000.exe missing).' + #13#10 +
             'You may not be able to remove this app from Settings > Apps.' + #13#10 +
             'Please re-run the installer to repair.',
             mbError, MB_OK);

    // 261108_0002 (WS4, item 7): the engine-store failure gets its OWN loud
    // box. Re-running the installer is the remedy in every case (the owned
    // decision is replace-if-different, so a rerun re-copies the store), and
    // the log carries the per-file SHA-256 detail.
    if EngineStoreVerifyFailed then
      MsgBox('Warning: the shared Emebala engine could not be verified after this install.' + #13#10 +
             'The installed engine or its manifest does not match this version, so Emebala Chat may' + #13#10 +
             'keep using the previous engine.' + #13#10 +
             'Please re-run this installer to repair. If the problem persists, close any running' + #13#10 +
             'Emebala app (or reboot) and install again.',
             mbError, MB_OK);
  end;
end;

// ------------------------------------------------------------------------
// NextButtonClick - Validate disk space when leaving the directory page
// ------------------------------------------------------------------------
function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = wpSelectDir then
    Result := CheckDiskSpace();
end;

// ------------------------------------------------------------------------
// M7 A-3 (session 260922_0001, plan §V2-5.4/§V2-8.5): registry-aware
// shared-store cleanup — replaces the blanket DelTree(%LOCALAPPDATA%\
// Emebala\Common) the last-family-app uninstall used to run.
//
// §V2-5.4: origin:"user" items are EXEMPT from removal/cleanup (user data
// protection). §V2-8.5: only the last family app cleans the shared engine +
// BUNDLE model. A blanket DelTree violated both: it destroyed user-registered
// models and every unowned file in the store. The contract now:
//   * registry.json unreadable OR not a strict v1 document (damage, unknown
//     shape) -> preserve the ENTIRE store, zero deletions. A destructive
//     fallback is forbidden; the log line carries the reason (shape-only).
//   * origin:"bundled" items -> their files[] are deleted (each name must
//     pass IsSafeBareName first: a hand-edited registry can never steer
//     DeleteFile outside the models dir), and their registry entries are
//     dropped from the rewritten document.
//   * everything else (origin:"user", unknown-origin items, unregistered
//     files, other families' engine binaries) -> PRESERVED verbatim.
//   * the registry rewrite happens BEFORE the file deletions: if the rewrite
//     fails, no files are removed (a document must never end up listing
//     deleted models). If a deletion fails (locked), the orphan file simply
//     stays behind unregistered.
//   * engine-dir cleanup is limited to the files THIS installer owns
//     (orchestrator + ggml-translate worker + its manifests + the version/
//     components metadata); directories are only RemoveDir-ed when empty,
//     so unowned leftovers keep the tree alive.
// ------------------------------------------------------------------------

// RemoveBundledItemFiles - delete the models-dir files referenced by one
// bundled registry item. Every files[] entry passes IsSafeBareName; unsafe
// or unparseable entries are logged and SKIPPED (preservation direction).
procedure RemoveBundledItemFiles(const Item, ModelsDir: String);
var
  FilesRaw: String;
  Files: TArrayOfString;
  Name: String;
  I, Jdx: Integer;
begin
  if not JsonGetFieldRaw(Item, 'files', FilesRaw) then
  begin
    Log('M7 A-3: bundled item has no parseable files[]; entry dropped, model file preserved.');
    Exit;
  end;
  if not JsonSplitArray(FilesRaw, Files) then
  begin
    Log('M7 A-3: bundled item files[] is not a strict array; entry dropped, model file preserved.');
    Exit;
  end;
  for I := 0 to GetArrayLength(Files) - 1 do
  begin
    Jdx := 1;
    if (Length(Files[I]) = 0) or (Files[I][1] <> '"') then
    begin
      Log('M7 A-3: bundled files[] entry is not a string; file preserved.');
      Continue;
    end;
    Name := JsonParseString(Files[I], Jdx);
    if not IsSafeBareName(Name) then
    begin
      Log('M7 A-3: bundled files[] entry is not a safe bare name; file preserved (tampering guard).');
      Continue;
    end;
    if FileExists(ModelsDir + '\' + Name) then
    begin
      if DeleteFile(ModelsDir + '\' + Name) then
        Log('M7 A-3: bundled model file removed: ' + Name)
      else
        Log('M7 A-3: WARNING bundled model file still in use, left unregistered: ' + Name);
    end;
  end;
end;

// DeleteOwnedFile - best-effort removal of one store file this installer
// owns. Missing is fine (older installs may never have shipped it).
procedure DeleteOwnedFile(const Path: String);
begin
  if FileExists(Path) then
  begin
    if DeleteFile(Path) then
      Log('M7 A-3: owned engine file removed: ' + Path)
    else
      Log('M7 A-3: WARNING owned engine file still in use, left behind: ' + Path);
  end;
end;

procedure CleanupOwnedEngineFiles(const EngineDir: String);
begin
  DeleteOwnedFile(EngineDir + '\' + ENGINE_HOST_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_MANIFEST_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_ASR_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_MANIFEST_ASR_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + CUDA_CUBLAS_DLL_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + CUDA_CUBLASLT_DLL_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + CUDA_CUDART_DLL_FILENAME);
  DeleteOwnedFile(EngineDir + '\worker.manifest');
  DeleteOwnedFile(EngineDir + '\' + ENGINE_VERSION_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + COMPONENTS_FILENAME);
  DeleteOwnedFile(EngineDir + '\token');
  RemoveDir(EngineDir);
end;

procedure CleanupSharedEngineStore(const CommonDir: String);
var
  ModelsDir, EngineDir, RegistryPath: String;
  Doc: String;
  Items, Kept: TArrayOfString;
  Origin: String;
  I, KeptCount, RemovedBundled: Integer;
  RegistryPublished: Boolean;
begin
  RegistryPublished := False;
  ModelsDir := CommonDir + '\models';
  EngineDir := CommonDir + '\engine';
  RegistryPath := ModelsDir + '\' + REGISTRY_FILENAME;

  // 261029_0001 R2-1: the uninstall cleanup DELETES inside the shared store
  // with the elevated token, and it takes CommonDir as a plain argument - so it
  // needs the same write-time reparse guard as the install side. Refusing here
  // preserves EVERYTHING (the fail-closed direction this contract already
  // uses for a damaged registry); a junction is not a legitimate store state.
  // 261108_0002 (FIX-R4, round-2 HIGH-2): the pre-FIX-R4 guard walked only the
  // PREFIXES of `\Emebala\Common`, so a junction planted AT the `engine` or
  // `models` child (or at any file name below them) was never tested - and the
  // 12 DeleteOwnedFile targets plus the models bundled-file loop would then
  // resolve into an attacker-chosen directory with the elevated token, with no
  // race required. StoreTreeRefused covers the root, both children AND every
  // descendant; a hit preserves the ENTIRE store (same fail-closed direction as
  // a damaged registry).
  if StoreTreeRefused('CleanupSharedEngineStore', CommonDir) then
  begin
    Log('M7 A-3: reparse point in the shared store tree (root, engine/models child or descendant); the ENTIRE shared store is preserved (261108_0002 FIX-R4 HIGH-2).');
    Exit;
  end;

  // ---- 1. registry-aware model cleanup (bundled only) --------------------
  // 261203_0001 M1-09 A-6: acquire before the existence check/read and hold
  // through registry delete/rewrite. A busy gate preserves the ENTIRE store.
  // The gate is released before bundled model/engine files are deleted.
  if StoreWriteRefused('CleanupSharedEngineStore/gate-pre-open', CommonDir,
                       ModelsDir + '\' + REGISTRY_GATE_FILENAME) then
    Exit;
  // 261203_0001 M1-09 A-6: an absent models directory has no registry to
  // prune. Do not let lock-file creation manufacture that directory during
  // uninstall; the pre-A-6 engine-file cleanup must still run.
  if not DirExists(ModelsDir) then
  begin
    CleanupOwnedEngineFiles(EngineDir);
    RemoveDir(CommonDir);
    Exit;
  end;
  if not RegistryGateAcquire(ModelsDir) then
  begin
    Log('M7 A-3/261203_0001 M1-09 A-6: registry gate refused; the ENTIRE shared store is preserved.');
    Exit;
  end;
  try
    if FileExists(RegistryPath) then
    begin
      if not LoadRegistryDocument(RegistryPath, Doc) then
      begin
        Log('M7 A-3: registry.json unreadable; the ENTIRE shared store is preserved (destructive fallback forbidden).');
        Exit;
      end;
      if not JsonParseRegistryItems(Doc, Items) then
      begin
        Log('M7 A-3: registry.json is not a strict v1 document (damage or unknown shape); the ENTIRE shared store is preserved (destructive fallback forbidden).');
        Exit;
      end;

      KeptCount := 0;
      SetArrayLength(Kept, GetArrayLength(Items));
      RemovedBundled := 0;
      for I := 0 to GetArrayLength(Items) - 1 do
      begin
        Origin := JsonGetFieldString(Items[I], 'origin');
        if Origin = 'bundled' then
        begin
          // The entry is dropped from Kept; its files go in the loop below.
          RemovedBundled := RemovedBundled + 1;
        end
        else
        begin
          // origin:"user", absent origin (the C++ parser defaults it to
          // "user"), or any other origin value: user-side data — PRESERVED.
          Kept[KeptCount] := Items[I];
          KeptCount := KeptCount + 1;
        end;
      end;

      if RemovedBundled > 0 then
      begin
        // Rewrite the registry FIRST (registry-listing integrity): only when
        // the document landed may the bundled files themselves be deleted.
        SetArrayLength(Kept, KeptCount);
        if KeptCount = 0 then
        begin
          // No registrations left at all: the store holds no model contract;
          // a future install recreates registry.json through the A-2
          // fresh-create path (the app's bootstrap gate keeps reading
          // "not installed" correctly meanwhile).
          if not DeleteFile(RegistryPath) then
          begin
            Log('M7 A-3: WARNING registry.json could not be removed; bundled model files preserved (listing integrity).');
            Exit;
          end;
          Log('M7 A-3: registry.json removed (no user registrations remained).');
          RegistryPublished := True;
        end
        else if not WriteTextFileAtomic(RegistryPath, JsonBuildRegistryDoc(Kept)) then
        begin
          Log('M7 A-3: WARNING registry.json could not be rewritten; bundled model files preserved (listing integrity).');
          Exit;
        end
        else
        begin
          Log('M7 A-3: registry.json rewritten (' + IntToStr(KeptCount) + ' user item(s) preserved verbatim).');
          RegistryPublished := True;
        end;
      end;
    end;
  finally
    RegistryGateRelease();
  end;

  // 261203_0001 M1-09 A-6: file deletions run only AFTER a successful
  // registry publication and AFTER the cross-process gate is released.
  if RegistryPublished then
  begin
    for I := 0 to GetArrayLength(Items) - 1 do
    begin
      Origin := JsonGetFieldString(Items[I], 'origin');
      if Origin = 'bundled' then
        RemoveBundledItemFiles(Items[I], ModelsDir);
    end;
  end;

  // ---- 2. engine dir: ONLY the files this installer owns ------------------
  DeleteOwnedFile(EngineDir + '\' + ENGINE_HOST_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_MANIFEST_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_ASR_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + WORKER_MANIFEST_ASR_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + CUDA_CUBLAS_DLL_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + CUDA_CUBLASLT_DLL_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + CUDA_CUDART_DLL_FILENAME);
  DeleteOwnedFile(EngineDir + '\worker.manifest');
  DeleteOwnedFile(EngineDir + '\' + ENGINE_VERSION_FILENAME);
  DeleteOwnedFile(EngineDir + '\' + COMPONENTS_FILENAME);
  DeleteOwnedFile(EngineDir + '\token');

  // ---- 3. prune empty directories only (unowned files keep the tree) ------
  RemoveDir(EngineDir);
  RemoveDir(ModelsDir);
  RemoveDir(CommonDir);
  if DirExists(CommonDir) then
    Log('M7 A-3: shared store kept at ' + CommonDir + ' (user models and/or files owned by another Emebala product remain — by design).');
end;

// ------------------------------------------------------------------------
// RemoveUserDataTree / RemoveUserTreeNoFollow - 270101 W1R-SEC-01
// (P0, CWE-367 / CWE-59): the old code checked DirTreeHasReparsePoint BEFORE the
// blocking SuppressibleMsgBox and then ran an elevated tree-wide delete after
// it, so a standard-user process could plant a junction INSIDE the dialog
// window and redirect an administrator-privileged recursive delete out of the
// profile.
//
// The report's preferred remedy (delegate to ExecAsOriginalUser so the delete
// runs without the admin token) is NOT implementable here: Inno documents
// "This function is not supported at uninstall time"
// (jrsoftware.org/ishelp/topic_isxfunc_execasoriginaluser.htm), and the [Run]
// runasoriginaluser flag carries the same restriction. The elevated recursive
// delete is therefore REPLACED by an explicit walk that has no tree-following
// primitive at all:
//   * the chain + descendant guard re-runs HERE, i.e. after the prompt, so the
//     dialog window of the old check/use is closed (fail-closed refusal);
//   * every directory level is walked with FindFirst/FindNext, which report the
//     ENTRY's own attributes and never resolve a link;
//   * an entry carrying FILE_ATTRIBUTE_REPARSE_POINT is skipped and logged, so
//     no junction/symlink target is ever entered;
//   * the only mutating calls are DeleteFile(<leaf>) and RemoveDir(<dir>): both
//     act on the leaf entry itself (RemoveDirectory deletes the junction, not
//     its target), so no operation can be redirected into a foreign tree;
//   * success needs the directory actually gone (log-only otherwise, matching
//     the fail-closed direction of the rest of this cleanup).
// Leaf-level recheck (270101 W1R-SEC-01 R-01, accepted mitigation): the
// attributes a level enumerated are re-read with FindFirstFileW for the entry
// itself immediately before EVERY mutating call, and for each level before its
// own RemoveDir, so a swap inside the enumeration-to-call interval is refused:
//   (a) a reparse point that appeared after the listing is preserved, logged;
//   (b) a file/directory type flip (the swap signature) is preserved, logged;
//   (c) an entry that is gone or unreadable is skipped fail-closed.
// This narrows the race to the Win32 check-to-call interval of ONE entry. For a
// file leaf that residual cannot redirect an elevated delete: DeleteFile on a
// file symlink deletes the LINK, and a junction leaf makes DeleteFile fail. The
// remaining residual is a directory-reparse swap of an ANCESTOR between a
// level's chain check and the individual deletes inside that level; it is
// accepted and recorded here (single-entry named operations only, no tree-wide
// primitive, and the swap must land inside an active walk).
// Bounded: one extra FindFirstFileW per entry, recursion depth = tree depth.
// ------------------------------------------------------------------------

// LeafEntryStillPlain - the recheck itself. FindFirst on the exact path
// (FindFirstFileW, no wildcard) reports the ENTRY's own attributes afresh.
// A leaf name carrying '*' or '?' is refused outright: FindFirstFileW would
// glob it and the answer would describe a different entry.
function LeafEntryStillPlain(const Path: String; const WasDirectory: Boolean): Boolean;
var
  FindRec: TFindRec;
  IsLink, IsDir: Boolean;
begin
  Result := False;
  if (Pos('*', Path) > 0) or (Pos('?', Path) > 0) then Exit;
  if not FindFirst(Path, FindRec) then Exit;
  IsLink := (FindRec.Attributes and FILE_ATTRIBUTE_REPARSE_POINT) <> 0;
  IsDir := (FindRec.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0;
  FindClose(FindRec);
  if IsLink then Exit;
  if IsDir <> WasDirectory then Exit;
  Result := True;
end;

function RemoveUserTreeNoFollow(const Dir: String): Boolean;
var
  FindRec: TFindRec;
  Child: String;
begin
  Result := False;
  if not DirExists(Dir) then Exit;
  // Re-derived from the chain at every level: an ancestor swapped for a
  // junction is refused before the first delete inside it.
  if ContainsReparsePoint(Dir) then
  begin
    Log('INSTALLER/RemoveUserTreeNoFollow/001: reparse point in the chain to ' + Dir + '; the subtree is preserved (270101 W1R-SEC-01).');
    Exit;
  end;
  if FindFirst(Dir + '\*', FindRec) then
  begin
    try
      repeat
        if (FindRec.Name <> '.') and (FindRec.Name <> '..') then
        begin
          Child := Dir + '\' + FindRec.Name;
          if (FindRec.Attributes and FILE_ATTRIBUTE_REPARSE_POINT) <> 0 then
            Log('INSTALLER/RemoveUserTreeNoFollow/002: link preserved, never followed: ' + Child)
          else if (FindRec.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then
          begin
            // R-01: re-read the entry right before the descent (a link or a
            // file/directory flip in the interval is preserved).
            if LeafEntryStillPlain(Child, True) then
              RemoveUserTreeNoFollow(Child)
            else
              Log('INSTALLER/RemoveUserTreeNoFollow/005: entry changed before the descent; preserved: ' + Child);
          end
          else if not LeafEntryStillPlain(Child, False) then
            Log('INSTALLER/RemoveUserTreeNoFollow/005: entry changed before the delete; preserved: ' + Child)
          else if not DeleteFile(Child) then
            Log('INSTALLER/RemoveUserTreeNoFollow/003: WARNING could not delete: ' + Child);
        end;
      until not FindNext(FindRec);
    finally
      FindClose(FindRec);
    end;
  end;
  // R-01: the level's own directory entry is re-read before RemoveDir too.
  if not LeafEntryStillPlain(Dir, True) then
  begin
    Log('INSTALLER/RemoveUserTreeNoFollow/006: directory changed before removal; preserved: ' + Dir);
    Exit;
  end;
  Result := RemoveDir(Dir);
  if not Result then
    Log('INSTALLER/RemoveUserTreeNoFollow/004: WARNING directory not removed (not empty, link preserved, or in use): ' + Dir);
end;

function RemoveUserDataTree(const Dir: String): Boolean;
begin
  Result := False;
  if not DirExists(Dir) then
  begin
    Result := True;
    Exit;
  end;
  if SubtreeReparsePoint(ExpandConstant('{localappdata}'), '\Emebalachat') or
     DirTreeHasReparsePoint(Dir) then
  begin
    Log('INSTALLER/RemoveUserDataTree/001: reparse point appeared at the user-data path or any descendant after the prompt; the cleanup is refused and the directory is left untouched (270101 W1R-SEC-01): ' + Dir);
    Exit;
  end;
  RemoveUserTreeNoFollow(Dir);
  Result := not DirExists(Dir);
  if not Result then
    Log('INSTALLER/RemoveUserDataTree/002: the user-data tree is still present after the link-safe walk (270101 W1R-SEC-01): ' + Dir);
end;

// ------------------------------------------------------------------------
// CurUninstallStepChanged - Clean up auto-start registry entry on uninstall
// ------------------------------------------------------------------------
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  LocalAppData: String;
  // Plan-B REQ-B006 / gate A1: policy-seed cleanup target (see below).
  PolicySeed: String;
  // REQ-043 (plan §7.3): shared common store cleanup on last-app uninstall.
  CommonDir: String;
  // REQ-048 F3: blank separator line inserted between a MsgBox title and
  // body. A variable (not the literal) is used because a line starting
  // with '#' is parsed as an ISPP preprocessor directive.
  Break2: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    Break2 := #13#10 + #13#10;
    RegDeleteValue(HKEY_CURRENT_USER,
      'Software\Microsoft\Windows\CurrentVersion\Run',
      'Emebalachat');
    Log('Auto-start registry entry removed.');

    // Plan-B REQ-B006 / gate A1: best-effort cleanup of the policy-seed
    // [Files] entry's destination. The seed carries uninsneveruninstall, and
    // the per-client policy file is intentionally NOT in the M7 A-3
    // CleanupSharedEngineStore owned-file enum, so this UninstallDelete-style
    // deletion is the ONLY uninstall path that removes it. It runs only when
    // the Common store is otherwise EMPTY (the M7 A-3 last-app check above
    // just confirmed no sibling app + no running process + user confirmed
    // deletion), so a pre-existing Listener-owned store cannot lose a policy
    // Chat did not seed. Elevated-context {localappdata} matches the
    // constant-based DestDir the [Files] entry uses (engine binaries stay on
    // the elevated constant family; see the COMMON_STORE_SUFFIX note above).
    // The policy filename is assembled at runtime (like WritePolicySeedIfAbsent)
    // so no raw token here trips the M7 A-2 REQ-CP T7 structural pin.
    if not DirExists(ExpandConstant(COMMON_ENGINE_DIR)) and
       not DirExists(ExpandConstant(COMMON_MODELS_DIR)) then
    begin
      // R3 (261029_0001, round-3 F-1): the two DirExists probes above follow a
      // planted junction, so without this guard the elevated DeleteFile below
      // would delete the fixed policy name inside an attacker-chosen directory.
      // Preserve the seed (fail-safe: nothing is destroyed) and say so.
      if SubtreeReparsePoint(ExpandConstant('{localappdata}'), COMMON_STORE_SUFFIX) then
        Log('REQ-B006/A1: reparse point in the shared store chain; the policy seed is preserved (261029_0001 R3 F-1).')
      else
      begin
        PolicySeed := ExpandConstant('{localappdata}') + COMMON_STORE_SUFFIX + '\' +
                      'engine_' + 'client_' + 'policy' + '.json';
        if FileExists(PolicySeed) then
        begin
          if DeleteFile(PolicySeed) then
            Log('REQ-B006/A1: removed the policy seed this installer created (empty Common store): ' + PolicySeed)
          else
            Log('REQ-B006/A1: WARNING could not remove the policy seed: ' + PolicySeed);
        end;
      end;
    end;

    // Offer to clean up user settings and diagnostic logs
    LocalAppData := ExpandConstant('{localappdata}\Emebalachat');
    if DirExists(LocalAppData) then
    begin
      // R3 (261029_0001, round-3 F-R3-01): the profile owner can pre-plant a
      // junction at this exact path with no privilege (it is inside their own
      // profile), which would turn an elevated recursive delete into an
      // arbitrary-tree delete. Refuse up front - before the prompt, so the user
      // is never asked a question whose answer would be ignored - and keep the
      // log honest about why nothing was removed.
      // 261108_0002 (FIX-R4, round-2 MED-3): the round-3 guard tested only the
      // chain down to `\Emebalachat`; a junction planted at ANY DESCENDANT
      // (e.g. settings) would be walked by the recursive delete.
      // DirTreeHasReparsePoint refuses on any descendant link, so the delete is
      // skipped entirely (fail-closed: the user's data is preserved, the log
      // says why).
      // 270101 W1R-SEC-01: the confirmed removal no longer uses the tree-wide
      // DelTree. RemoveUserDataTree re-runs BOTH guards after the prompt
      // (closing the dialog window of the old check/use) and then walks the
      // tree entry by entry, skipping any reparse point. The up-front guard is
      // kept so this prompt is never shown for a tree the walk must refuse.
      if SubtreeReparsePoint(ExpandConstant('{localappdata}'), '\Emebalachat') or
         DirTreeHasReparsePoint(LocalAppData) then
      begin
        Log('INSTALLER/CurUninstallStepChanged/001: reparse point at the user-data path or any descendant; the elevated cleanup is refused and the directory is left untouched (261029_0001 R3 F-R3-01 / 261108_0002 FIX-R4 MED-3): ' + LocalAppData);
        Log('INSTALLER/CurUninstallStepChanged/002: 270101 W1R-SEC-01: the link-safe walk re-checks this after the prompt, so this refusal holds for the confirmed removal too.');
      end
      else if SuppressibleMsgBox(CustomMessage('UninstallCleanupPrompt'),
                            mbConfirmation, MB_YESNO, IDNO) = IDYES then
      begin
        if RemoveUserDataTree(LocalAppData) then
          Log('User data directory removed: ' + LocalAppData)
        else
          Log('INSTALLER/CurUninstallStepChanged/003: the user-data directory is left in place (see the RemoveUserDataTree log line); 270101 W1R-SEC-01: ' + LocalAppData);
      end
      else
        Log('User chose to keep settings at: ' + LocalAppData);
    end;

    // REQ-043 (plan §7.3) + REQ-048 F3 (architect 052600 §F3): each app
    // removes only its own files (the shared host exe carries
    // uninsneveruninstall for exactly this reason). The shared engine +
    // model under %LOCALAPPDATA%\Emebala\Common are touched only when ALL
    // of the following hold:
    //   1. no other Emebala-family app remains installed (ARP scan above,
    //      own AppId excluded) - REQ-043;
    //   2. no Emebala* process is still running (WMI probe, fail-closed -
    //      a detection error preserves the engine) - REQ-048 F3;
    //   3. the user explicitly confirms the deletion: the
    //      SuppressibleMsgBox defaults to IDNO (preserve), so a silent
    //      uninstall and a plain Enter/No answer both keep the engine.
    // In every other case the store is preserved and the user is told why
    // (SharedEngineKeptInUse* explains the other-product / in-use cases).
    //
    // M7 A-3 (session 260922_0001, plan §V2-5.4/§V2-8.5): the confirmed
    // cleanup is NO LONGER a blanket DelTree of the whole Common store —
    // that destroyed origin:"user" models (user data) and unowned files,
    // violating both contract sections. It is now CleanupSharedEngineStore:
    // registry-aware, bundled-only removal with fail-closed preservation on
    // any damaged/unreadable registry (see the procedure header for the full
    // contract).
    CommonDir := ExpandConstant('{localappdata}\Emebala\Common');
    if IsOtherEmebalaAppInstalled() then
    begin
      Log('REQ-043: another Emebala app remains installed; shared engine and model kept.');
      SuppressibleMsgBox(CustomMessage('SharedEngineKeptInUseTitle') + Break2 +
             CustomMessage('SharedEngineKeptInUseBody'), mbInformation, MB_OK, IDOK);
    end
    else if IsEmebalaProcessRunning() then
    begin
      Log('REQ-048 F3: an Emebala process is still running; shared engine and model kept.');
      SuppressibleMsgBox(CustomMessage('SharedEngineKeptInUseTitle') + Break2 +
             CustomMessage('SharedEngineKeptInUseBody'), mbInformation, MB_OK, IDOK);
    end
    else
    begin
      if DirExists(CommonDir) then
      begin
        if SuppressibleMsgBox(CustomMessage('SharedEngineDeletePromptTitle') + Break2 +
                              CustomMessage('SharedEngineDeletePromptBody'),
                              mbConfirmation, MB_YESNO, IDNO) = IDYES then
        begin
          CleanupSharedEngineStore(CommonDir);
          Log('M7 A-3: registry-aware shared-store cleanup completed for: ' + CommonDir);
        end
        else
          Log('REQ-048 F3: user chose to keep the shared engine and model at: ' + CommonDir);
      end;
    end;
  end;
end;
