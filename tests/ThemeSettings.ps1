# Invoked on the private desktop used by EditModeWindows.py.
param([long]$Window, [string]$Expected, [string]$Choice, [string]$Action, [string]$ErrorFile, [string]$ToggleGpuFrom, [string]$TogglePreferVst3From, [int]$Ports = -1, [int]$Cables = -1)
$ErrorActionPreference = 'Stop'
try {
    Add-Type -AssemblyName UIAutomationClient
    $dialog = [Windows.Automation.AutomationElement]::FromHandle([IntPtr]$Window)
    function FindControl([string]$id) {
        $condition = [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::AutomationIdProperty, $id)
        $dialog.FindFirst([Windows.Automation.TreeScope]::Descendants, $condition)
    }
    $labels = @{
        GeneralNav = 'General'; FoldersNav = 'Plugin Folders'; PresetsNav = 'Presets'; GuideNav = 'User Guide';
        UpdateNav = 'Updates'; FeedbackNav = 'Feedback'; AboutNav = 'About';
        NeumorphismTheme = 'Neumorphism'; GraphicRealismTheme = 'Graphic Realism';
        PortOpacity = 'Port Opacity'; CableOpacity = 'Cable Opacity';
        SaveSettings = 'Save'; CancelSettings = 'Cancel'
    }
    foreach ($id in $labels.Keys) {
        if ((FindControl $id).Current.Name -cne $labels[$id]) { throw "Unexpected Settings label for $id." }
    }
    $radioButton = [Windows.Automation.PropertyCondition]::new([Windows.Automation.AutomationElement]::ControlTypeProperty,
        [Windows.Automation.ControlType]::RadioButton)
    if ($dialog.FindAll([Windows.Automation.TreeScope]::Descendants, $radioButton).Count -ne 2) {
        throw 'Settings should offer exactly two themes.'
    }
    if ((FindControl 'EnglishLanguage') -or (FindControl 'ChineseLanguage')) {
        throw 'Settings should offer no language selector.'
    }
    $selection = [Windows.Automation.SelectionItemPattern]::Pattern
    if (-not (FindControl $Expected).GetCurrentPattern($selection).Current.IsSelected) {
        throw "Expected $Expected to be selected."
    }
    (FindControl $Choice).GetCurrentPattern($selection).Select()
    foreach ($pair in @{PortOpacity=$Ports; CableOpacity=$Cables}.GetEnumerator()) {
        if ($pair.Value -lt 0) { continue }
        $range = (FindControl $pair.Key).GetCurrentPattern([Windows.Automation.RangeValuePattern]::Pattern)
        $range.SetValue($pair.Value)
        if ($range.Current.Value -ne $pair.Value) { throw "Unexpected opacity for $($pair.Key)." }
    }
    if ($ToggleGpuFrom) {
        $gpu=(FindControl 'GpuAcceleration').GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern)
        if ($gpu.Current.ToggleState.ToString() -ne $ToggleGpuFrom) { throw "Unexpected GPU acceleration preference." }
        $gpu.Toggle()
    }
    if ($TogglePreferVst3From) {
        $formats=(FindControl 'PreferVst3').GetCurrentPattern([Windows.Automation.TogglePattern]::Pattern)
        if ($formats.Current.ToggleState.ToString() -ne $TogglePreferVst3From) { throw "Unexpected VST3 preference." }
        $formats.Toggle()
    }
    (FindControl $Action).GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
} catch {
    $_.ToString() | Set-Content -LiteralPath $ErrorFile
    exit 1
}
