# Windows must not move interrupts between cores: the phone's hypervisor (Gunyah) loses them or crashes over it
# (vgic_list_irq: source != NULL). 4 = Lock Interrupt Routing. -Off: 0 = Windows' default. All power plans, mains and battery.
param([switch]$Off)
$v= if($Off){0}else{4}; $s='48672f38-7a9a-4bb2-8bf8-3d85be19de4e'; $m='2bfc24f9-5ea2-4801-8213-3dbae01aa39d'
powercfg /l | sls '[0-9a-f]{8}-[0-9a-f-]{27}' | % { $g=$_.Matches[0].Value; powercfg /setacvalueindex $g $s $m $v; powercfg /setdcvalueindex $g $s $m $v }
powercfg /setactive SCHEME_CURRENT
"IRQ MODE " + ((powercfg /qh SCHEME_CURRENT $s $m | sls 'Current') -join ' ')
