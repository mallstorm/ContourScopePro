@file:OptIn(androidx.compose.material3.ExperimentalMaterial3Api::class)
package ms.contour.scope.vpn

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.luminance
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import ms.contour.scope.design.TextDialog

private val generalDark:Boolean @Composable get()=MaterialTheme.colorScheme.surface.luminance()<0.45f
internal val GeneralBg:Color @Composable get()=if(generalDark)Color(0xFF08181E)else Color(0xFFF1F7F8)
internal val GeneralCard:Color @Composable get()=if(generalDark)Color(0xFF102B35)else Color(0xFFE5F0F2)
internal val GeneralLine:Color @Composable get()=if(generalDark)Color(0xFF21444F)else Color(0xFF9BB8BE)
internal val GeneralText:Color @Composable get()=if(generalDark)Color(0xFFE5DFCF)else Color(0xFF19373E)
internal val GeneralMuted:Color @Composable get()=if(generalDark)Color(0xFF9EB1B7)else Color(0xFF425E64)
internal val GeneralAccent:Color @Composable get()=if(generalDark)Color(0xFF65CBE6)else Color(0xFF00667B)
internal val GeneralGood:Color @Composable get()=if(generalDark)Color(0xFF7AD9AF)else Color(0xFF176447)
private val GeneralBad:Color @Composable get()=if(generalDark)Color(0xFFE99A91)else Color(0xFFA52E34)
private val GeneralSelected:Color @Composable get()=if(generalDark)Color(0xFF132E38)else Color(0xFFD4EAEE)
private val GeneralRegular:Color @Composable get()=if(generalDark)Color(0xFF0D232C)else Color(0xFFF8FCFC)
private val GeneralSelectedBorder:Color @Composable get()=if(generalDark)Color(0xFF467F91)else Color(0xFF317A8D)

@Composable
internal fun GeneralVpnDashboard(vm: VpnViewModel, connect: () -> Unit, page: (Int) -> Unit,
                                 qrScanner: @Composable ((String) -> Unit, () -> Unit) -> Unit) {
    val context = LocalContext.current
    val recovered = remember(context) { vm.recoveredCatalogue() }
    var recoveryOpen by remember { mutableStateOf(false) }
    var query by rememberSaveable { mutableStateOf("") }
    var filter by rememberSaveable { mutableStateOf(GeneralVpnFilter.ALL.name) }
    var sort by rememberSaveable { mutableStateOf(GeneralVpnSort.PING.name) }
    var favorites by rememberSaveable { mutableStateOf(false) }
    var importing by remember { mutableStateOf(false) }
    var sources by remember { mutableStateOf(false) }
    var sortMenu by remember { mutableStateOf(false) }
    var tools by remember { mutableStateOf(false) }
    var menu by remember { mutableStateOf<GeneralVpnProfile?>(null) }
    var rename by remember { mutableStateOf<GeneralVpnProfile?>(null) }
    var remove by remember { mutableStateOf<GeneralVpnProfile?>(null) }
    val profiles = vm.generalProfiles()
    val configuration=LocalConfiguration.current
    val fontScale=LocalDensity.current.fontScale
    val columns = GeneralVpnPresentation.responsiveColumns(vm.generalColumns,configuration.screenWidthDp,fontScale)
    val shown = remember(profiles,query,filter,favorites,sort) {
        GeneralVpnPresentation.visible(profiles,query,GeneralVpnFilter.valueOf(filter),favorites,GeneralVpnSort.valueOf(sort))
    }
    val statusColor = when {
        vm.generalHealthVerified -> GeneralGood
        vm.generalHealthFailed -> GeneralBad
        else -> GeneralAccent
    }
    val running = profiles.firstOrNull { it.running }
    val selected = profiles.firstOrNull { it.selected }
    val placeholders = profiles.filter { it.placeholder }
    val usable = profiles.filterNot { it.placeholder }
    if(recoveryOpen && recovered!=null) AlertDialog(onDismissRequest={recoveryOpen=false},
        title={Text("Метаданные из резервной копии")},text={
            Column(Modifier.fillMaxWidth().heightIn(max=380.dp).verticalScroll(androidx.compose.foundation.rememberScrollState())) {
                Text(vm.recoveredCatalogueDetails(recovered), style=MaterialTheme.typography.bodySmall)
            }
        },confirmButton={TextButton({recoveryOpen=false}){Text("Закрыть")}})
    Column(Modifier.fillMaxSize().background(GeneralBg).padding(horizontal=12.dp)) {
        Spacer(Modifier.height(8.dp))
        Surface(shape=RoundedCornerShape(14.dp),color=GeneralCard,border=BorderStroke(1.dp,GeneralLine)) {
            Column(Modifier.fillMaxWidth().padding(13.dp)) {
                Row(verticalAlignment=Alignment.CenterVertically) {
                    Icon(Icons.Rounded.Shield,null,tint=if(vm.active) statusColor else GeneralAccent,modifier=Modifier.size(28.dp))
                    Spacer(Modifier.width(10.dp))
                    Column(Modifier.weight(1f)) {
                        Text(vm.generalStatusTitle(),fontSize=12.sp,lineHeight=14.sp,color=if(vm.active) statusColor else GeneralMuted,fontWeight=FontWeight.Bold)
                        Text(running?.name ?: if(vm.active) vm.runningProfile.ifBlank { vm.mode.title } else selected?.name ?: "Выберите профиль",
                            fontSize=17.sp,lineHeight=19.sp,fontWeight=FontWeight.Bold,color=GeneralText,maxLines=1,overflow=TextOverflow.Ellipsis)
                    }
                    Text(running?.ping?.takeIf { it >= 0 }?.let { "$it мс" } ?: "—",fontSize=11.sp,lineHeight=13.sp,color=GeneralGood)
                }
                Spacer(Modifier.height(7.dp))
                Row {
                    Text(running?.let { listOf(it.protocol,it.transport).filter(String::isNotBlank).joinToString(" · ") } ?: vm.mode.title,
                        Modifier.weight(1f),fontSize=11.sp,lineHeight=13.sp,color=GeneralMuted,maxLines=1,overflow=TextOverflow.Ellipsis)
                    Box {
                        Text((if(vm.generalConnectedForMillis>=0)GeneralVpnPresentation.duration(vm.generalConnectedForMillis)+" · " else "")+"Режим ⌄",
                            Modifier.clickable { tools=true }.padding(start=8.dp),fontSize=10.sp,lineHeight=12.sp,color=GeneralAccent)
                        DropdownMenu(expanded=tools,onDismissRequest={tools=false}) {
                            VpnMode.entries.forEach { mode -> DropdownMenuItem(text={Text(mode.title)},enabled=!vm.active && !vm.busy && !vm.generalLoading && !vm.generalSelecting,onClick={
                                tools=false; if(!vm.active && !vm.busy) vm.mode=mode else vm.appliedNote="Сначала выключите VPN для смены режима"
                            }) }
                            DropdownMenuItem(text={Text("Приложения общего VPN")},onClick={tools=false;page(10)})
                            DropdownMenuItem(text={Text("Автосмена сервера")},onClick={tools=false;page(6)})
                            DropdownMenuItem(text={Text("Все настройки общего профиля")},onClick={tools=false;page(9)})
                            DropdownMenuItem(text={Text("DNS")},onClick={tools=false;page(2)})
                            DropdownMenuItem(text={Text("Свои адреса")},onClick={tools=false;page(0)})
                            DropdownMenuItem(text={Text("Журнал / причина ошибки")},onClick={tools=false;page(5)})
                        }
                    }
                }
                HorizontalDivider(Modifier.padding(vertical=8.dp),color=GeneralLine)
                val scope = DeviceAppScope.fromStored(vm.targets, vm.targetsExcluded)
                Row(Modifier.fillMaxWidth().clickable { page(10) }.padding(bottom=6.dp),verticalAlignment=Alignment.CenterVertically) {
                    Icon(Icons.Rounded.Apps,null,tint=GeneralAccent,modifier=Modifier.size(16.dp))
                    Text("Приложения VPN",Modifier.padding(start=5.dp).weight(1f),fontSize=11.sp,lineHeight=13.sp,color=GeneralMuted)
                    Text(scope.compactLabel(),fontSize=10.sp,lineHeight=12.sp,color=GeneralAccent)
                    Icon(Icons.Rounded.ChevronRight,null,tint=GeneralAccent,modifier=Modifier.size(15.dp))
                }
                Row(Modifier.fillMaxWidth().clickable { page(3) },verticalAlignment=Alignment.CenterVertically) {
                    Icon(Icons.Rounded.Shield,null,tint=GeneralAccent,modifier=Modifier.size(16.dp))
                    Text("Маршруты",Modifier.padding(start=5.dp).weight(1f),fontSize=11.sp,lineHeight=13.sp,color=GeneralMuted)
                    Text("Доменная маршрутизация",fontSize=10.sp,lineHeight=12.sp,color=GeneralAccent)
                }
            }
        }
        if(vm.message.isNotBlank())Text(vm.message,Modifier.fillMaxWidth().clickable {page(5)}.padding(vertical=3.dp),fontSize=10.sp,lineHeight=12.sp,color=if(vm.active)statusColor else GeneralMuted,maxLines=3,overflow=TextOverflow.Ellipsis)
        if(recovered!=null && (recovered.optJSONArray("profiles")?.length()?:0) + (recovered.optJSONArray("sources")?.length()?:0)>0)
            Text("Метаданные из копии: повторный импорт ключей и подписок необходим ›",Modifier.fillMaxWidth().clickable { recoveryOpen=true }.padding(vertical=4.dp),fontSize=11.sp,lineHeight=13.sp,color=GeneralAccent)
        GeneralVpnPresentation.distinctNote(vm.message, vm.appliedNote)?.let { note ->
            Text(note,Modifier.fillMaxWidth().clickable { vm.appliedNote="" }.padding(vertical=3.dp),
                fontSize=10.sp,lineHeight=12.sp,color=GeneralMuted,maxLines=2,overflow=TextOverflow.Ellipsis)
        }
        if(placeholders.isNotEmpty()) Text("Ошибочных записей: ${placeholders.size}. Обновите подписку или нажмите, чтобы удалить заглушку.",
            Modifier.fillMaxWidth().clickable { menu=placeholders.first() }.padding(vertical=4.dp),fontSize=11.sp,lineHeight=13.sp,
            color=GeneralBad,maxLines=2,overflow=TextOverflow.Ellipsis)
        Row(Modifier.fillMaxWidth().height(48.dp),verticalAlignment=Alignment.CenterVertically) {
            Text("Профили",fontSize=19.sp,lineHeight=21.sp,fontWeight=FontWeight.Bold,color=GeneralText)
            Text(usable.size.toString(),Modifier.padding(start=9.dp).weight(1f),fontSize=12.sp,lineHeight=14.sp,color=GeneralMuted)
            Button(onClick={importing=true},enabled=!vm.generalLoading && !vm.generalSelecting,shape=RoundedCornerShape(9.dp),
                colors=ButtonDefaults.buttonColors(containerColor=GeneralAccent,contentColor=GeneralBg),
                contentPadding=PaddingValues(horizontal=12.dp),modifier=Modifier.height(34.dp)) {
                Icon(Icons.Rounded.Add,null,Modifier.size(18.dp));Text("Импорт",fontSize=12.sp,lineHeight=14.sp,fontWeight=FontWeight.Bold)
            }
        }
        Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(5.dp),verticalAlignment=Alignment.CenterVertically) {
            GeneralVpnFilter.entries.forEach { f ->
                val count = when(f) { GeneralVpnFilter.ALL -> usable.size; GeneralVpnFilter.SUBSCRIPTIONS -> usable.count { it.source }; else -> usable.count { !it.source } }
                GeneralChip("${f.title} $count",filter==f.name,Modifier.weight(if(f==GeneralVpnFilter.SUBSCRIPTIONS)1.3f else 1f)) { filter=f.name }
            }
            Surface(shape=RoundedCornerShape(8.dp),color=GeneralCard,border=BorderStroke(1.dp,GeneralLine),modifier=Modifier.height(30.dp)) {
                Row(verticalAlignment=Alignment.CenterVertically) {
                    IconButton(onClick={vm.refreshGeneral()},enabled=!vm.generalLoading && !vm.generalSelecting && vm.generalSources.isNotEmpty(),modifier=Modifier.size(30.dp)) {
                        Icon(Icons.Rounded.Refresh,"Обновить все подписки",tint=GeneralAccent,modifier=Modifier.size(17.dp))
                    }
                    Text(vm.generalSources.size.toString()+" ›",Modifier.clickable { sources=true }.padding(end=7.dp,top=5.dp,bottom=5.dp),
                        color=GeneralText,fontSize=11.sp,lineHeight=13.sp)
                }
            }
        }
        Spacer(Modifier.height(7.dp))
        Row(Modifier.fillMaxWidth(),horizontalArrangement=Arrangement.spacedBy(7.dp),verticalAlignment=Alignment.CenterVertically) {
            Surface(shape=RoundedCornerShape(8.dp),color=GeneralCard,border=BorderStroke(1.dp,GeneralLine),modifier=Modifier.weight(1f).height(36.dp)) {
                Row(Modifier.padding(horizontal=8.dp),verticalAlignment=Alignment.CenterVertically) {
                    Icon(Icons.Rounded.Search,null,tint=GeneralMuted,modifier=Modifier.size(17.dp))
                    androidx.compose.foundation.text.BasicTextField(query,{query=it},singleLine=true,
                        textStyle=androidx.compose.ui.text.TextStyle(color=GeneralText,fontSize=12.sp,lineHeight=14.sp),
                        modifier=Modifier.padding(start=7.dp).fillMaxWidth(),
                        decorationBox={ inner -> if(query.isEmpty()) Text("Поиск профиля",fontSize=12.sp,lineHeight=14.sp,color=GeneralMuted);inner() })
                }
            }
            Row(Modifier.clip(RoundedCornerShape(8.dp)).background(GeneralCard).padding(3.dp),horizontalArrangement=Arrangement.spacedBy(2.dp)) {
                for(n in 1..3) GeneralChip("▥ $n",vm.generalColumns==n,Modifier.width(37.dp).semantics{contentDescription="Столбцов: $n"}) { vm.chooseGeneralColumns(n) }
            }
        }
        Row(Modifier.fillMaxWidth().height(31.dp),verticalAlignment=Alignment.CenterVertically) {
            Box {
                Text("↕ "+GeneralVpnSort.valueOf(sort).title,Modifier.clickable { sortMenu=true },fontSize=11.sp,lineHeight=13.sp,color=GeneralMuted)
                DropdownMenu(sortMenu,{sortMenu=false}) {
                    GeneralVpnSort.entries.forEach { value -> DropdownMenuItem(text={Text(value.title)},onClick={sort=value.name;sortMenu=false}) }
                    DropdownMenuItem(text={Text(if(vm.pingingServers) "Проверка…" else "Проверить TCP-пинг")},enabled=!vm.pingingServers,onClick={sortMenu=false;vm.pingServers()})
                    DropdownMenuItem(text={Text("Выбрать минимальный TCP-пинг")},enabled=vm.serverPings.any { it.value>=0 },onClick={sortMenu=false;vm.switchToFastest()})
                }
            }
            Spacer(Modifier.weight(1f))
            Text((if(favorites) "★ " else "☆ ")+"Избранные",Modifier.clickable { favorites=!favorites },fontSize=11.sp,lineHeight=13.sp,color=if(favorites)GeneralAccent else GeneralMuted)
        }
        if(vm.generalLoading || vm.generalSelecting || vm.pingingServers) LinearProgressIndicator(Modifier.fillMaxWidth().height(2.dp),color=GeneralAccent)
        if(shown.isEmpty()) Box(Modifier.weight(1f).fillMaxWidth(),contentAlignment=Alignment.Center) {
            Text(if(profiles.isEmpty()) "Добавьте подписку или отдельный профиль" else "Ничего не найдено",fontSize=13.sp,lineHeight=15.sp,color=GeneralMuted)
        } else LazyVerticalGrid(columns=GridCells.Fixed(columns),modifier=Modifier.weight(1f).fillMaxWidth(),
            horizontalArrangement=Arrangement.spacedBy(if(columns==3)5.dp else 7.dp),verticalArrangement=Arrangement.spacedBy(6.dp),
            contentPadding=PaddingValues(bottom=8.dp)) {
            items(shown,key={it.id}) { profile -> GeneralVpnTile(profile,columns,
                onSelect={if(profile.placeholder)menu=profile else vm.selectGeneral(profile.id)},onMenu={menu=profile},
                enabled=profile.placeholder || !vm.generalLoading && !vm.generalSelecting && !vm.busy && (!vm.active || vm.serverActive)) }
        }
        HorizontalDivider(color=GeneralLine)
        Surface(shape=RoundedCornerShape(12.dp),color=GeneralCard,border=BorderStroke(1.dp,GeneralLine),modifier=Modifier.padding(vertical=8.dp)) {
            Row(Modifier.fillMaxWidth().padding(horizontal=10.dp,vertical=7.dp),verticalAlignment=Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("ТРАФИК VPN",fontSize=9.sp,lineHeight=11.sp,color=GeneralMuted,fontWeight=FontWeight.Bold)
                    Text(if(vm.generalTrafficAvailable)"↓ "+GeneralVpnPresentation.rate(vm.generalDownRate)+"   ↑ "+GeneralVpnPresentation.rate(vm.generalUpRate) else "↓ —   ↑ —",
                        fontSize=11.sp,lineHeight=13.sp,color=if(vm.generalTrafficAvailable)GeneralGood else GeneralMuted)
                    if(vm.active) Text(vm.generalBridgeTotals?.let { (down,up) -> "TUN с замера: ↓ "+GeneralVpnPresentation.rate(down).removeSuffix("/с")+" ↑ "+GeneralVpnPresentation.rate(up).removeSuffix("/с") } ?: "TUN: ожидаем счётчики",
                        fontSize=9.sp,lineHeight=11.sp,color=GeneralMuted,maxLines=2)
                }
                OutlinedButton(onClick={if(vm.active || vm.busy)vm.stop() else connect()},enabled=vm.active || vm.busy || !vm.generalLoading && !vm.generalSelecting && !(vm.mode==VpnMode.SERVER && selected?.placeholder==true),shape=RoundedCornerShape(9.dp),
                    contentPadding=PaddingValues(horizontal=12.dp),modifier=Modifier.height(34.dp),border=BorderStroke(1.dp,GeneralAccent)) {
                    Icon(Icons.Rounded.PowerSettingsNew,null,Modifier.size(17.dp),tint=GeneralAccent)
                    Text(if(vm.active) "Отключить" else if(vm.busy) "Отмена" else "Подключить",Modifier.padding(start=6.dp),fontSize=12.sp,lineHeight=14.sp,color=GeneralAccent)
                }
            }
        }
    }
    if(importing) GeneralVpnImportSheet(vm, qrScanner) { importing=false }
    if(sources) GeneralVpnSourcesSheet(vm,{sources=false}) { sources=false;importing=true }
    menu?.let { p ->
        AlertDialog(onDismissRequest={menu=null},title={Text(p.name)},text={
            Column {
                Text(p.protocol+" · "+p.endpoint,style=MaterialTheme.typography.bodySmall)
                if(p.placeholder) {
                    Text("Поставщик вернул сообщение об ошибке, а не сервер. Обновите подписку, проверьте её состояние или импортируйте исправленную ссылку.",color=MaterialTheme.colorScheme.error)
                    TextButton(onClick={menu=null;sources=true}){Text("Управление подписками")}
                } else {
                    TextButton(onClick={vm.toggleGeneralFavorite(p.id);menu=null}) { Text(if(p.favorite)"Убрать из избранных" else "В избранные") }
                    if(!p.id.startsWith("uce:")) {
                        TextButton(onClick={vm.setReserve(p.id);menu=null}) { Text(if(vm.reserveServer==p.id)"Убрать резерв" else "Сделать резервным") }
                        TextButton(onClick={menu=null;page(1)}) { Text("Подробности / резервное переключение") }
                    } else Text("Движок sing-box. Проверка выхода выполняется после подключения. Для смены профиля сначала отключите VPN.",color=GeneralMuted)
                }
            }
        },confirmButton={if(p.placeholder)TextButton(onClick={menu=null}){Text("Закрыть")}
            else TextButton(onClick={menu=null;rename=p}){Text("Переименовать")}},
            dismissButton={TextButton(onClick={menu=null;remove=p},enabled=!p.running){Text(if(p.placeholder)"Удалить заглушку" else "Удалить")}})
    }
    rename?.let { p -> TextDialog("Название сервера",p.name,"Название",onClose={rename=null}) {vm.renameServer(p.id,it);rename=null} }
    remove?.let { p -> AlertDialog(onDismissRequest={remove=null},title={Text(if(p.placeholder)"Удалить ошибочную запись?" else "Удалить профиль?")},text={Text(if(p.placeholder)"Удалится только эта заглушка. Подписка и остальные профили сохранятся." else if(p.id.startsWith("uce:")) "Будет убран из общего списка. Сервер в сканере и карточках останется." else p.name)},
        confirmButton={TextButton(onClick={vm.deleteGeneral(p.id);remove=null}){Text("Удалить")}},
        dismissButton={TextButton(onClick={remove=null}){Text("Отмена")}}) }
}

@Composable
private fun GeneralChip(text: String, selected: Boolean, modifier: Modifier=Modifier, click: () -> Unit) {
    Surface(shape=RoundedCornerShape(8.dp),color=if(selected)Color(0xFF173D49) else Color(0xFF152E37),
        border=BorderStroke(1.dp,if(selected)GeneralAccent else GeneralLine),
        modifier=modifier.height((30*LocalDensity.current.fontScale.coerceIn(1f,2f)).dp).semantics{this.selected=selected}.clickable(onClick=click)) {
        Box(Modifier.padding(horizontal=5.dp),contentAlignment=Alignment.Center) {
            Text(text,fontSize=10.sp,lineHeight=12.sp,color=if(selected)GeneralAccent else GeneralMuted,maxLines=1,overflow=TextOverflow.Ellipsis)
        }
    }
}

@Composable
internal fun GeneralVpnTile(p: GeneralVpnProfile, columns: Int, onSelect: () -> Unit, onMenu: () -> Unit, modifier: Modifier = Modifier, enabled: Boolean = true) {
    val height = GeneralVpnPresentation.responsiveHeight(columns,LocalDensity.current.fontScale)
    val pingColor = if(p.placeholder)GeneralBad else if(p.ping == null)GeneralMuted else if(p.ping < 0)GeneralBad else GeneralGood
    val pingText = if(p.placeholder)"Ошибка" else p.ping?.let { if(it>=0)"$it мс" else "нет" } ?: "—"
    Surface(shape=RoundedCornerShape(10.dp),color=if(p.running)GeneralCard else if(p.selected)GeneralSelected else GeneralRegular,
        border=BorderStroke(if(p.running)1.5.dp else 1.dp,if(p.placeholder)GeneralBad else if(p.running)GeneralAccent else if(p.selected)GeneralSelectedBorder else GeneralLine),
        modifier=modifier.fillMaxWidth().height(height.dp).semantics{selected=p.selected;contentDescription=p.name+", "+p.protocol+(if(p.running)", активен" else if(p.selected)", выбран" else "")}.clickable(enabled=enabled,onClick=onSelect)) {
        Box(Modifier.fillMaxSize().padding(horizontal=if(columns==1)10.dp else 7.dp,vertical=5.dp)) {
            if(columns==1) {
                Row(verticalAlignment=Alignment.CenterVertically) {
                    Text(GeneralVpnPresentation.flag(p.name),fontSize=17.sp,lineHeight=19.sp,modifier=Modifier.width(29.dp))
                    Column(Modifier.weight(1f)) {
                        Text(GeneralVpnPresentation.title(p.name),fontSize=12.sp,lineHeight=14.sp,fontWeight=if(p.running)FontWeight.Bold else FontWeight.Normal,color=GeneralText,maxLines=1,overflow=TextOverflow.Ellipsis)
                        Text(GeneralVpnPresentation.masked(p.endpoint),fontSize=9.sp,lineHeight=11.sp,color=GeneralMuted,maxLines=1,overflow=TextOverflow.Ellipsis)
                        Text(listOf(p.protocol,p.transport).filter(String::isNotBlank).joinToString(" · "),fontSize=10.sp,lineHeight=12.sp,color=GeneralAccent,maxLines=1,overflow=TextOverflow.Ellipsis)
                    }
                    Column(horizontalAlignment=Alignment.End) {
                        Text(pingText,fontSize=11.sp,lineHeight=13.sp,color=pingColor,fontWeight=FontWeight.Bold)
                        if(p.running || p.selected)Text(if(p.running)"АКТИВЕН" else "ВЫБРАН",fontSize=8.sp,lineHeight=10.sp,color=if(p.running)GeneralAccent else GeneralMuted)
                    }
                    IconButton(onClick=onMenu,modifier=Modifier.width(25.dp).height(42.dp)){Icon(Icons.Rounded.MoreVert,"Профиль: "+p.name,tint=GeneralMuted,modifier=Modifier.size(17.dp))}
                }
            } else Column(Modifier.fillMaxSize(),verticalArrangement=Arrangement.SpaceBetween) {
                Row(verticalAlignment=Alignment.CenterVertically) {
                    Text(GeneralVpnPresentation.flag(p.name),fontSize=12.sp,lineHeight=14.sp,modifier=Modifier.width(21.dp))
                    Text(GeneralVpnPresentation.title(p.name),fontSize=if(columns==3)10.sp else 11.sp,lineHeight=13.sp,color=GeneralText,fontWeight=if(p.running)FontWeight.Bold else FontWeight.Normal,
                        modifier=Modifier.weight(1f),maxLines=1,overflow=TextOverflow.Ellipsis)
                    if(columns==2) Icon(Icons.Rounded.MoreVert,"Открыть меню",tint=GeneralMuted,modifier=Modifier.size(12.dp).clickable(onClick=onMenu))
                }
                if(columns==2) Text(GeneralVpnPresentation.masked(p.endpoint),fontSize=9.sp,lineHeight=11.sp,color=GeneralMuted,maxLines=1,overflow=TextOverflow.Ellipsis)
                Row(verticalAlignment=Alignment.CenterVertically) {
                    Text(if(columns==2)listOf(p.protocol,p.transport).filter(String::isNotBlank).joinToString(" · ") else p.protocol,
                        fontSize=if(columns==3)9.sp else 10.sp,lineHeight=12.sp,color=GeneralAccent,modifier=Modifier.weight(1f),maxLines=1,overflow=TextOverflow.Ellipsis)
                    Text(pingText,fontSize=10.sp,lineHeight=12.sp,color=pingColor,fontWeight=FontWeight.Bold)
                }
                if(columns==3) Row {
                    Text(p.transport,fontSize=8.sp,lineHeight=10.sp,color=GeneralMuted,modifier=Modifier.weight(1f),maxLines=1,overflow=TextOverflow.Ellipsis)
                    Text(if(p.running)"●" else "⋮",fontSize=9.sp,lineHeight=11.sp,color=if(p.running)GeneralGood else GeneralMuted,modifier=Modifier.clickable(onClick=onMenu))
                }
            }
        }
    }
}
