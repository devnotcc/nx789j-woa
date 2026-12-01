# Run locally on Windows after the owner brings up PCIe. Queries present devices only.
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$devices = Get-PnpDevice -PresentOnly
$keys = @(
    'DEVPKEY_Device_HardwareIds'
    'DEVPKEY_Device_CompatibleIds'
    'DEVPKEY_Device_LocationPaths'
    'DEVPKEY_Device_Parent'
    'DEVPKEY_Device_ProblemCode'
    'DEVPKEY_Device_DriverInfPath'
    'DEVPKEY_Device_Service'
)

# Include other PCI network controllers in case the expected device ID differs.
$controllers = foreach ($device in $devices) {
    if ($device.InstanceId -notlike 'PCI\*') { continue }
    $properties = @{}
    foreach ($property in Get-PnpDeviceProperty -InstanceId $device.InstanceId -KeyName $keys -ErrorAction SilentlyContinue) {
        $properties[$property.KeyName] = $property.Data
    }
    $expectedId = $device.InstanceId -match '^PCI\\VEN_17CB&DEV_110E(?:&|\\)'
    $compatibleIds = @($properties['DEVPKEY_Device_CompatibleIds'])
    $networkClass = [bool]($compatibleIds -like 'PCI\CC_02*')
    if ($expectedId -or $networkClass -or $device.Class -eq 'Net') {
        [pscustomobject][ordered]@{
            ExpectedPeachId = $expectedId
            InstanceId = $device.InstanceId
            Name = $device.FriendlyName
            Status = $device.Status
            ProblemCode = $properties['DEVPKEY_Device_ProblemCode']
            LocationPaths = @($properties['DEVPKEY_Device_LocationPaths']) -join ', '
            Parent = $properties['DEVPKEY_Device_Parent']
            HardwareIds = @($properties['DEVPKEY_Device_HardwareIds']) -join ', '
            DriverInf = $properties['DEVPKEY_Device_DriverInfPath']
            Service = $properties['DEVPKEY_Device_Service']
        }
    }
}

if ($controllers) {
    $controllers
} else {
    Write-Warning 'No present PCI network controller was found.'
}
if (-not ($controllers | Where-Object ExpectedPeachId)) {
    Write-Warning 'The expected PCI VEN_17CB and DEV_110E ID was absent from the present devices.'
}
