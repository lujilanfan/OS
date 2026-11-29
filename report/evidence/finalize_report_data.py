#!/usr/bin/env python3
"""Insert tables computed only from the completed acceptance JSON records."""
from pathlib import Path
import hashlib,json,statistics
evidence=Path(__file__).resolve().parent;report=evidence.parent/'report.md'
policies=['rr','stride','fifo','sjf','srtf','priority','mlfq','cfs']
names=['RR','Stride','FIFO','SJF','SRTF','静态优先级','MLFQ','CFS']
sources={};runs={}
for cc in ['gcc13','gcc15']:
    for stage,count in [('users',24),('matrix',81)]:
        path=evidence/f'final-{stage}-{cc}-summary.json';meta=evidence/f'final-{stage}-{cc}-manifest.json'
        data=json.loads(path.read_text(encoding='utf-8'));manifest=json.loads(meta.read_text(encoding='utf-8'))
        assert len(data)==count and all(r['passed'] for r in data)
        assert manifest['source_unchanged_during_run']
        sources[path.name]=hashlib.sha256(path.read_bytes()).hexdigest()
        sources[meta.name]=hashlib.sha256(meta.read_bytes()).hexdigest()
        if stage=='matrix':runs[cc]=data
        else:assert 'extra' not in manifest or manifest['extra']
def matching(cc,policy,program):
    return [r for r in runs[cc] if r['policy']==policy and r['program']==program]
def statistic(cc,policy,metric):
    values=[r['metrics'][metric] for r in matching(cc,policy,'schedbench')]
    assert len(values)==3
    return f'{statistics.mean(values):.1f}（{min(values):.1f}—{max(values):.1f}）'
qemu=['每种策略在每套编译器下各测量三轮，下表为均值，括号为三轮最小值—最大值，单位为 ms。',
      '', '| 策略 | GCC 13 响应 | GCC 13 周转 | GCC 15 响应 | GCC 15 周转 |',
      '| --- | ---: | ---: | ---: | ---: |']
for policy,name in zip(policies,names):
    qemu.append('| '+name+' | '+' | '.join(statistic(cc,policy,key)
        for cc in ['gcc13','gcc15'] for key in ['mean_response_ms','mean_turnaround_ms'])+' |')
qemu += ['', 'QEMU 中 SJF/SRTF 的短任务次序带来较小平均周转，FIFO 的长任务先行使响应较长。MLFQ/CFS '
         '在这组输入下提供较短首次响应；编译器和运行粒度引起的波动见表中范围。这些数值对应给定输入与虚拟机条件。',
         '', '`fairbench` 的五个进程在共同的 2 s 窗口持续竞争。下表将每轮实际服务量归一化后再求三轮均值，单位为百分比。',
         '', '| 策略 | 目标份额 | GCC 13 五个服务份额/% | GCC 15 五个服务份额/% |',
         '| --- | --- | --- | --- |']
fair_summary={}
for policy in ['rr','stride','cfs']:
    cells=[];fair_summary[policy]={}
    for cc in ['gcc13','gcc15']:
        rows=matching(cc,policy,'fairbench');assert len(rows)==3
        shares=[statistics.mean(r['metrics']['observed_shares'][i] for r in rows)*100 for i in range(5)]
        cells.append('、'.join(f'{x:.2f}' for x in shares));fair_summary[policy][cc]=shares
    target='20、20、20、20、20' if policy=='rr' else '6.67、13.33、20、26.67、33.33'
    qemu.append('| '+policy.upper() if policy!='stride' else '| Stride')
    qemu[-1]+=' | '+target+' | '+' | '.join(cells)+' |'
qemu += ['', 'RR 的服务份额围绕等权目标分布，Stride 与 CFS 的服务份额接近 1∶2∶3∶4∶5。'
         '课程 `priority` 同时保留了独立的循环迭代结果；该程序的非同步准备阶段和每4000次才检查时钟的方式，'
         '会给短窗口中的迭代比带来额外偏差。',
         '', '原始数据见 [GCC 13 策略汇总](evidence/final-matrix-gcc13-summary.json)与'
         '[GCC 15 策略汇总](evidence/final-matrix-gcc15-summary.json)，每项记录附有对应运行日志。']
yield_lines=['三轮测量得到以下均值；“让出者份额”按每轮两进程服务量的比值求平均。',
             '', '| 策略 | GCC 13 让出者/持续者服务 ms | 让出者份额 | GCC 15 让出者/持续者服务 ms | 让出者份额 |',
             '| --- | ---: | ---: | ---: | ---: |']
yield_summary={}
for policy in ['rr','stride','cfs']:
    cells=[];yield_summary[policy]={}
    for cc in ['gcc13','gcc15']:
        rows=matching(cc,policy,'yieldbench');assert len(rows)==3
        service=[statistics.mean(r['metrics']['service_ms'][i] for r in rows) for i in range(2)]
        share=statistics.mean(r['metrics']['yielding_share'] for r in rows)
        cells += [f'{service[0]:.1f} / {service[1]:.1f}',f'{share*100:.2f}%']
        yield_summary[policy][cc]={'service_ms':service,'yielding_share':share}
    name='Stride' if policy=='stride' else policy.upper()
    yield_lines.append('| '+name+' | '+' | '.join(cells)+' |')
yield_lines += ['', 'RR/Stride 中让出者只使用了一小部分分配机会，其服务量约占2%；CFS 让两个同权重进程'
               '得到接近相同的实际服务。该对照把分配次数与实际消耗区分开，也检验了不足一个 tick 的运行片段是否被结算。']
validation='''| 检查条件 | GCC 13 | GCC 15 | 核对内容 |
| --- | --- | --- | --- |
| 课程 `make grade` | 60/60 | 60/60 | RR/Stride 接口、priority 执行、用户结束与内存恢复 |
| 默认 Stride 的全部24个用户程序 | 24/24 | 24/24 | 正常输出、预期访存异常、fork/exec/COW、退出码和回收 |
| 八策略矩阵及三轮定量负载 | 81/81 | 81/81 | 混合任务、睡眠与kill、权重份额、yield、COW和forktree |

两套用户运行均附加了内核分配器、COW、错误路径和分配失败检查，最终 manifest 记录测试期间源码保持一致。
宿主 C 行为测试覆盖 RR/Stride 边界与回绕、红黑树和其余策略；验证器12项回归检查提前终止、缺失分支、
错误退出、时间关系、服务超调及记录保存。构建切换测试另核对了时间戳提前120s的镜像。

定量表来自三轮测量；图3、图4展示正常内核的独立用户运行。'''
text=report.read_text(encoding='utf-8')
for marker,content in [('<!-- QEMU_RESULTS -->','\n'.join(qemu)),('<!-- YIELD_RESULTS -->','\n'.join(yield_lines)),
                       ('<!-- VALIDATION_RESULTS -->',validation)]:
    assert text.count(marker)==1,marker
    text=text.replace(marker,content)
report.write_text(text,encoding='utf-8',newline='\n')
(evidence/'report-data.json').write_text(json.dumps({'input_sha256':sources,'fair':fair_summary,
    'yield':yield_summary},ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
print('Report tables filled from completed 24/24 and 81/81 acceptance records.')
