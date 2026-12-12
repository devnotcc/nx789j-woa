Get-Content C:\peach-stage1\a2dp.log -ErrorAction SilentlyContinue
"task: " + (Get-ScheduledTask nxa2dp -ErrorAction SilentlyContinue).State
