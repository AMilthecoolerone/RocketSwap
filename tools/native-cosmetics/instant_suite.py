"""Validate local settings for the native UI's post-match automation."""
import math

MAPS={'current','random','Stadium_P','EuroStadium_P','CS_P','Park_P','TrainStation_P'}

def normalize(config):
    if not isinstance(config,dict):raise ValueError('Invalid Instant Suite settings')
    out={}
    for name,default in [('enabled',False),('queue',True),('casual',False),('privateMatches',False),('autoGG',False)]:
        value=config.get(name,default)
        if not isinstance(value,bool):raise ValueError('Invalid Instant Suite switch: '+name)
        out[name]=value
    out['action']=config.get('action','freeplay')
    if out['action'] not in ('stay','freeplay','menu'):raise ValueError('Choose a supported post-match action')
    out['map']='current'
    delay=config.get('delay',1)
    if isinstance(delay,bool) or not isinstance(delay,(int,float)) or not math.isfinite(delay):
        raise ValueError('Choose a finite post-match delay')
    out['delay']=min(30,max(0,float(delay)))
    return out


def wire(config):
    c=normalize(config)
    return '|'.join(['1' if c['enabled'] else '0','1' if c['queue'] else '0',c['action'],
                     format(c['delay'],'.3f'),c['map'],'1' if c['casual'] else '0',
                     '1' if c['privateMatches'] else '0','1' if c['autoGG'] else '0'])
