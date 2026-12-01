package ms.contour.scope.design

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import java.text.DateFormat
import java.util.Date

fun clock(ms:Long)=if(ms>0) DateFormat.getDateTimeInstance(DateFormat.SHORT,DateFormat.MEDIUM).format(Date(ms)) else "—"

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun Chips(options:List<String>,selected:String,select:(String)->Unit){
    Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),horizontalArrangement=Arrangement.spacedBy(6.dp)){
        options.forEach{FilterChip(it==selected,{select(it)},{Text(it)})}
    }
}
